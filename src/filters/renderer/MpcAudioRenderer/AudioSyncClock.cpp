/*
 * (C) 2018-2025 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "stdafx.h"
#include "AudioSyncClock.h"
#include "DSUtil/DSUtil.h"

CAMSchedule* CAudioSyncClock::CreateRateSchedule()
{
	HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	if (!event) {
		return nullptr;
	}
	auto schedule = new(std::nothrow) CAMSchedule(event);
	if (!schedule) {
		CloseHandle(event);
	}
	return schedule;
}

CAudioSyncClock::CAudioSyncClock(LPUNKNOWN pUnk, HRESULT* phr)
	: CAudioSyncClock(pUnk, phr, CreateRateSchedule())
{
}

CAudioSyncClock::CAudioSyncClock(LPUNKNOWN pUnk, HRESULT* phr, CAMSchedule* schedule)
	: CBaseReferenceClock(L"MPC Audio Sync Clock", pUnk, phr, schedule)
	, m_ownsRateSchedule(schedule != nullptr)
{
	if (!m_ownsRateSchedule) {
		return; // retain the base clock's ordinary scheduler on allocation failure
	}
	m_hRateAdviseStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (m_hRateAdviseStop) {
		m_hRateAdviseThread = CreateThread(nullptr, 0, RateAdviseThread, this, 0, nullptr);
	}
	if (!m_hRateAdviseThread) {
		if (phr) {
			*phr = E_OUTOFMEMORY;
		}
		return;
	}
	SetThreadPriority(m_hRateAdviseThread, THREAD_PRIORITY_TIME_CRITICAL);
}

CAudioSyncClock::~CAudioSyncClock()
{
	if (m_hRateAdviseThread) {
		SetEvent(m_hRateAdviseStop);
		WaitForSingleObject(m_hRateAdviseThread, INFINITE);
		CloseHandle(m_hRateAdviseThread);
	}
	if (m_hRateAdviseStop) {
		CloseHandle(m_hRateAdviseStop);
	}
	if (m_ownsRateSchedule) {
		CloseHandle(m_pSchedule->GetEvent());
		delete m_pSchedule;
		m_pSchedule = nullptr;
	}
}

DWORD WINAPI CAudioSyncClock::RateAdviseThread(LPVOID context)
{
	return static_cast<CAudioSyncClock*>(context)->RateAdviseLoop();
}

DWORD CAudioSyncClock::RateAdviseLoop()
{
	HANDLE events[] = {m_hRateAdviseStop, m_pSchedule->GetEvent()};
	DWORD wait = INFINITE;
	for (;;) {
		const auto result = WaitForMultipleObjects(2, events, FALSE, wait);
		if (result != WAIT_OBJECT_0 + 1 && result != WAIT_TIMEOUT) {
			break;
		}
		const auto next = m_pSchedule->Advise(GetPrivateTime() + OneMillisecond);
		if (next == MAX_TIME) {
			wait = INFINITE;
			continue;
		}

		// CAMSchedule's deadlines are graph time. Convert them back to real
		// time so faster playback does not leave the scheduler asleep too long.
		CAutoLock lock(this);
		const auto physicalNow = GetPhysicalTime();
		const auto physicalDue = m_rateTimelineRunning
			? m_physicalOrigin + m_rateTimeline.ToPhysical(next - m_graphOrigin)
			: next - m_referenceOffset;
		const auto delta = std::max<REFERENCE_TIME>(0, physicalDue - physicalNow);
		const auto ms = std::max<REFERENCE_TIME>(1, (delta + OneMillisecond - 1) / OneMillisecond);
		wait = static_cast<DWORD>(std::min<REFERENCE_TIME>(ms, INFINITE - 1));
	}
	return 0;
}

REFERENCE_TIME CAudioSyncClock::GetPrivateTime()
{
	CAutoLock lock(this);
	const auto physical = GetPhysicalTime();
	if (!SupportsDynamicRate()) {
		return physical;
	}
	return m_rateTimelineRunning
		? m_graphOrigin + m_rateTimeline.ToMedia(physical - m_physicalOrigin)
		: physical + m_referenceOffset;
}

REFERENCE_TIME CAudioSyncClock::ResumeRateTimeline(REFERENCE_TIME graphStart)
{
	CAutoLock lock(this);
	if (!SupportsDynamicRate()) {
		m_graphOrigin = graphStart;
		return graphStart;
	}
	const auto physicalNow = GetPhysicalTime();
	const auto graphNow = m_rateTimelineRunning
		? m_graphOrigin + m_rateTimeline.ToMedia(physicalNow - m_physicalOrigin)
		: physicalNow + m_referenceOffset;
	m_graphOrigin = graphStart;
	m_physicalOrigin = physicalNow - m_rateTimeline.ToPhysical(graphNow - graphStart);
	m_rateTimelineRunning = true;
	TriggerThread();
	return m_physicalOrigin;
}

void CAudioSyncClock::PauseRateTimeline()
{
	CAutoLock lock(this);
	if (m_rateTimelineRunning) {
		const auto physical = GetPhysicalTime();
		m_referenceOffset = m_graphOrigin
			+ m_rateTimeline.ToMedia(physical - m_physicalOrigin) - physical;
		m_rateTimelineRunning = false;
		TriggerThread();
	}
}

REFERENCE_TIME CAudioSyncClock::ResetRateTimeline()
{
	CAutoLock lock(this);
	if (!SupportsDynamicRate()) {
		return m_graphOrigin;
	}
	const bool running = m_rateTimelineRunning;
	const auto graphOrigin = m_graphOrigin;
	PauseRateTimeline();
	m_rateTimeline.Reset();
	return running ? ResumeRateTimeline(graphOrigin) : m_physicalOrigin;
}

bool CAudioSyncClock::SchedulePlaybackRate(REFERENCE_TIME physical, REFERENCE_TIME media, double rate)
{
	CAutoLock lock(this);
	// Never rewrite a part of the clock that has already been presented.
	const auto now = m_rateTimelineRunning
		? std::max<REFERENCE_TIME>(0, GetPhysicalTime() - m_physicalOrigin) : 0;
	if (physical < now) {
		media += static_cast<REFERENCE_TIME>(std::llround((now - physical) * rate));
		physical = now;
	}
	const bool ok = m_rateTimeline.Schedule(physical, media, rate);
	if (ok) {
		// Pending audio and video only need the recent mapping. Retain a
		// generous history and discard it on a real seek/new segment.
		m_rateTimeline.PruneBefore(now - 60LL * UNITS);
		TriggerThread();
	}
	return ok;
}

REFERENCE_TIME CAudioSyncClock::ToPhysicalStreamTime(REFERENCE_TIME media)
{
	CAutoLock lock(this);
	return m_rateTimeline.ToPhysical(media);
}

REFERENCE_TIME CAudioSyncClock::GetPhysicalTime()
{
	CAutoLock lock(this);

#ifdef _DEBUG
	const REFERENCE_TIME oldCounterOffset = m_counterOffset;
#endif

	REFERENCE_TIME audioClockTime, counterTime, clockTime;
	if (SUCCEEDED(GetAudioClockTime(&audioClockTime, &counterTime))) {
		clockTime = audioClockTime;
		m_counterOffset = audioClockTime - counterTime;
	} else {
		clockTime = m_counterOffset + GetPerfCounter();
	}

#ifdef _DEBUG
	const REFERENCE_TIME counterOffsetDiff = m_counterOffset - oldCounterOffset;
	if (std::abs(counterOffsetDiff) >= OneMillisecond * 5) {
		DLog(L"CAudioSyncClock::GetPrivateTime() : jitter %.2f ms", counterOffsetDiff / 10000.0f);
	}
#endif

	return clockTime;
}

void CAudioSyncClock::Slave(IAudioClock* pAudioClock, const REFERENCE_TIME audioStart)
{
	DLog(L"CAudioSyncClock::Slave()");

	ASSERT(pAudioClock);

	CAutoLock lock(this);

	m_pAudioClock = pAudioClock;
	m_audioStart = audioStart;
	m_audioOffset = 0;
	m_audioStartPosition = 0;
	m_pAudioClock->GetPosition(&m_audioStartPosition, nullptr);
	if (SupportsDynamicRate()) {
		TriggerThread();
	}
}

void CAudioSyncClock::UnSlave()
{
	DLog(L"CAudioSyncClock::UnSlave()");

	CAutoLock lock(this);

	m_pAudioClock = nullptr;
	if (SupportsDynamicRate()) {
		TriggerThread();
	}
}

bool CAudioSyncClock::IsSlave()
{
	CAutoLock lock(this);
	return m_pAudioClock != nullptr;
}

void CAudioSyncClock::OffsetAudioClock(const REFERENCE_TIME offsetTime)
{
	CAutoLock lock(this);

	m_audioOffset += offsetTime;
	if (SupportsDynamicRate()) {
		TriggerThread();
	}
}

HRESULT CAudioSyncClock::GetAudioClockTime(REFERENCE_TIME* pAudioTime, REFERENCE_TIME* pCounterTime)
{
    CheckPointer(pAudioTime, E_POINTER);

    CAutoLock lock(this);

	if (m_pAudioClock) {
		UINT64 audioFrequency, audioPosition, audioTime;
		if (SUCCEEDED(m_pAudioClock->GetFrequency(&audioFrequency))
				&& SUCCEEDED(m_pAudioClock->GetPosition(&audioPosition, &audioTime))
				&& audioFrequency != 0 && audioPosition > m_audioStartPosition) {
			const LONGLONG counterTime = GetPerfCounter();
			const LONGLONG clockTime   = llMulDiv(audioPosition - m_audioStartPosition, UNITS, audioFrequency, 0)
										 + m_audioStart + m_audioOffset + counterTime - audioTime;

			*pAudioTime = clockTime;

			if (pCounterTime)
				*pCounterTime = counterTime;

			return S_OK;
		}

		return E_FAIL;
	}

	return E_FAIL;
}
