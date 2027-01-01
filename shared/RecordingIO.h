#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef int (*SevenDataCallback)(void* context, const char* slot, const char* staging, int discard);
int SevenExecuteRecording(unsigned kind, void* context, SevenDataCallback execute, int failure);
int SevenExecuteProfile(void* context, SevenDataCallback execute, int failure);
void SevenRecordingFailed(unsigned kind);
int SevenReplaySlot(void);
#ifdef __cplusplus
}
#endif
