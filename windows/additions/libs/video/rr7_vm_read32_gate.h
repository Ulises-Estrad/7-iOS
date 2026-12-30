#ifndef RR7_VM_READ32_GATE_H
#define RR7_VM_READ32_GATE_H
#ifdef __cplusplus
extern "C" {
#endif
void rr7_vm_read32_set_mode(int mode);
void rr7_vm_read32_set_measure(int measure);
unsigned long long rr7_vm_read32_get_entries(unsigned path);
int rr7_vm_read32_get_mode(void);
int rr7_vm_read32_is_measuring(void);
int rr7_vm_read32_diagnostics_active(void);
#ifdef __cplusplus
}
#endif
#endif
