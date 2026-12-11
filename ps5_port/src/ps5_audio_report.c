/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <PsyX/PsyX_audio.h>
#include <SDL.h>
#include <stdio.h>
#include "ps5_boot_trace.h"

/* Main-thread snapshots only; no filesystem work in the audio callback. */
void ps5_audio_report(const char* phase)
{
    PsyXAudioStatus status = {0};
    char line[768];
    const char* driver = SDL_GetCurrentAudioDriver();
    PsyX_AudioGetStatus(&status);
    snprintf(line, sizeof(line),
             "[AUDIO] %s driver=%s state=%d result=%d rate=%u rendered=%llu submitted=%llu underrun=%llu detail=%s",
             phase, driver ? driver : "none", status.state, status.result, status.active_rate,
             (unsigned long long)status.canonical_frames_rendered,
             (unsigned long long)status.device_frames_submitted,
             (unsigned long long)status.underrun_frames, status.diagnostic);
    ps5_boot_stage("a", line);
}
