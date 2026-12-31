__thread int c_tls = 5;

int c_tls_bump(int x) {
    c_tls += x;
    return c_tls;
}

extern __thread int ccap_tls;

int c_tls_check_ccap(void) {
    ccap_tls += 2;
    return ccap_tls;
}
