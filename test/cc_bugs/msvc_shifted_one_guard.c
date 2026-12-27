/* The number of bits each value needs: cl 19.51 at /O2 prints 0 10 0 4 where
   15 10 6 4 is right. */
#include <stdio.h>

__declspec(noinline) void bits(int count, const long long *n, int *out)
{
    for (int j = 0; j < count; j++) {
        int i = 0;
        while ((unsigned char)((1ll << i) < n[j])) i++;
        out[j] = i;
    }
}

int main(void)
{
    static const long long n[4] = { 20000, 1000, 50, 9 };
    int out[4];
    bits(4, n, out);
    for (int j = 0; j < 4; j++) printf("%d ", out[j]);
    printf("\n");
    return 0;
}
