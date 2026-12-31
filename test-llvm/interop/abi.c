typedef struct { char a; } S1;
typedef struct { char a; char b; } S2;
typedef struct { char a; short b; } S4;
typedef struct { int a; int b; } S8;
typedef struct { int a; int b; int c; } S12;
typedef struct { long long a; long long b; } S16;
typedef struct { float x; float y; } V2;
typedef struct { double x; double y; } V16d;

S1 c_mk1(char a) { S1 s; s.a = a; return s; }
int c_use1(S1 s) { return s.a; }
S2 c_mk2(char a, char b) { S2 s; s.a = a; s.b = b; return s; }
int c_use2(S2 s) { return s.a * 10 + s.b; }
S4 c_mk4(char a, short b) { S4 s; s.a = a; s.b = b; return s; }
int c_use4(S4 s) { return s.a + s.b; }
S8 c_mk8(int a, int b) { S8 s; s.a = a; s.b = b; return s; }
int c_use8(S8 s) { return s.a * 10 + s.b; }
S12 c_mk12(int a) { S12 s; s.a = a; s.b = a + 1; s.c = a + 2; return s; }
int c_use12(S12 s) { return s.a + s.b + s.c; }
S16 c_mk16(long long a, long long b) { S16 s; s.a = a; s.b = b; return s; }
long long c_use16(S16 s) { return s.a + s.b; }
V2 c_addv(V2 a, V2 b) { V2 r; r.x = a.x + b.x; r.y = a.y + b.y; return r; }
V16d c_add16d(V16d a, V16d b) { V16d r; r.x = a.x + b.x; r.y = a.y + b.y; return r; }
int c_apply(int (*f)(int), int x) { return f(x); }

extern S8 ccap_mk8(int a, int b);
extern int ccap_use8(S8 s);
extern S4 ccap_mk4(char a, short b);
extern int ccap_use4(S4 s);
extern S12 ccap_mk12(int a);
extern int ccap_use12(S12 s);
extern int ccap_dbl(int x);

int c_check_ccap(void) {
    S8 s8 = ccap_mk8(7, 8);
    S4 s4 = ccap_mk4(-2, 300);
    S12 s12 = ccap_mk12(4);
    return c_use8(s8) + ccap_use8(s8) + c_use4(s4) + ccap_use4(s4)
         + c_use12(s12) + ccap_use12(s12) + c_apply(ccap_dbl, 6);
}
