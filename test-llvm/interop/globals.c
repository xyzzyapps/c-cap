int c_global = 5;
int c_arr[3] = {10, 20, 30};

extern int ccap_global;
extern int ccap_arr[4];

int c_bump(int x) {
    c_global += x;
    return c_global;
}

int c_check_ccap_globals(void) {
    ccap_global += 100;
    ccap_arr[1] = 55;
    return ccap_global + ccap_arr[1];
}
