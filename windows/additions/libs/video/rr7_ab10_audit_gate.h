#ifndef RR7_AB10_AUDIT_GATE_H
#define RR7_AB10_AUDIT_GATE_H
#ifdef __cplusplus
extern "C" {
#endif
void rr7_ab10_audit_request(void);
void rr7_ab10_cache_init(int available);
void rr7_ab10_cache_set_mode(int mode);
int rr7_ab10_cache_get_mode(void);
int rr7_ab10_cache_available(void);
void rr7_7988_cache_init(int available);
int rr7_7988_cache_available(void);
void rr7_7988_cache_set_mode(int mode);
int rr7_7988_cache_get_mode(void);
unsigned long long rr7_7988_count(int admitted);
#ifdef __cplusplus
}
#endif
#endif
