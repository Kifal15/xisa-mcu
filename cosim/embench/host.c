/* Native reference: run one program on the host for one and for three iterations; print its result
 * if the program's own check passes both times. */
#include <stdio.h>
#define C_(a, b, c) a##b##c
#define C(a, b, c) C_(a, b, c)
void C(emb_, EMB, _init)(void); int C(emb_, EMB, _verify)(int); int C(emb_, EMB, _body)(int);
#define S_(x) #x
#define S(x) S_(x)
int main(void) {
    C(emb_, EMB, _init)(); int a = C(emb_, EMB, _body)(1), va = C(emb_, EMB, _verify)(a), b = C(emb_, EMB, _body)(3), vb = C(emb_, EMB, _verify)(b);
    printf("%s %d %s\n", S(EMB), a, va && vb && a == b ? "ok" : "FAILED"); return 0;
}
