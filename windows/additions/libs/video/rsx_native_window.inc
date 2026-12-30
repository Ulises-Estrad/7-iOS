/* One native D3D window per backend generation. No renderer-state read or
 * queue attachment is exposed to independent UI threads. The creator publishes
 * only after CreateWindowEx returns, and every destroy path unpublishes first.
 * Callers must still validate the handle and may not retain it across calls. */
static PVOID volatile s_rsx_native_window;

uintptr_t rsx_d3d12_backend_native_window(void)
{
    return (uintptr_t)InterlockedCompareExchangePointer(&s_rsx_native_window,
                                                       NULL, NULL);
}

static void rsx_native_window_publish(HWND window)
{
    InterlockedExchangePointer(&s_rsx_native_window, (PVOID)window);
}

static void rsx_native_window_clear(HWND window)
{
    /* A delayed destroy for an older handle must not erase its successor. */
    InterlockedCompareExchangePointer(&s_rsx_native_window, NULL, (PVOID)window);
}
