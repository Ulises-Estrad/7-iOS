/* Optional renderer-owner counter of successful DXGI Present returns. */
#ifndef RR7_PRESENT_QPC
#define RR7_PRESENT_QPC QueryPerformanceCounter
#endif
static struct {int enabled,invalid;unsigned long long count;LONGLONG qpc;}rr7_present_counter;
static void rr7_present_note(HRESULT result) {
    if(!rr7_present_counter.enabled || result!=S_OK)return;
    DWORD error=GetLastError();int eno=errno;LARGE_INTEGER q;
    if(!RR7_PRESENT_QPC(&q)||q.QuadPart<=0||q.QuadPart<=rr7_present_counter.qpc)rr7_present_counter.invalid=1;
    else {rr7_present_counter.count++;rr7_present_counter.qpc=q.QuadPart;}
    errno=eno;SetLastError(error);
}
