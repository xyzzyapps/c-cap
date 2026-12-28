# Literate c cap test

Prose is ignored; a fenced block tagged `cap` is compiled as dialect source.

```cap
import core.stdc.stdio;

int main() {
    version (c_cap) {
        printf("c_cap ");
    } else {
        return 1;
    }
    version (ccap) {
        printf("ccap ");
    } else {
        return 1;
    }
    version (CCAP) {
        printf("CCAP ");
    } else {
        return 1;
    }
    version (dmm) {
        printf("dmm ");
    } else {
        return 1;
    }
    printf("ok\n");
    return 0;
}
```
