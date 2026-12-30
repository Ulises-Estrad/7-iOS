#ifndef RR7_SPU_DIRECT_GATE_H
#define RR7_SPU_DIRECT_GATE_H
#ifdef __cplusplus
extern "C" {
#endif
void rr7_dsp_direct_init(int available);
/* -1=configured0/1,0=all reference,1=all direct,2=B488 direct/shuffles reference. */
void rr7_dsp_direct_set_mode(int mode);
void rr7_dsp_direct_set_measure(int measure);
/* Combined complete-call entries for B488,08560,08890 by selected table mode:
 * 0=all reference,1=all direct,2=B488 direct/shuffles reference. Quiet calls
 * never count; entries describe table modes, not individual kernel variants. */
unsigned long long rr7_dsp_direct_get_entries(unsigned path);
int rr7_dsp_direct_get_mode(void);
int rr7_dsp_direct_is_measuring(void);
int rr7_dsp_direct_unavailable(void);
#ifdef __cplusplus
}
#endif
#endif
