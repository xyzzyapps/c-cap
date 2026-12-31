int shared_atomic = 0;

int c_atomic_add(int v) {
    int old = __atomic_fetch_add(&shared_atomic, v, 5);
    return old;
}

int c_atomic_load(void) {
    int v = 0;
    __atomic_load(&shared_atomic, &v, 5);
    return v;
}
