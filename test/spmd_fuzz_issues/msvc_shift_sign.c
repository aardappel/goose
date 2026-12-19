#include <stdio.h>
#include <stdint.h>

/* Bit 2 of x: shifted left by 5, it is the sign bit of the low byte. */
__declspec(noinline) int bit2(int x)
{
    int8_t k = (int8_t)x;
    return (int8_t)((uint64_t)k << 5) < 0;
}

/* Bit 10 of x, the same way through 16 bits. */
__declspec(noinline) int bit10(int x)
{
    int16_t k = (int16_t)x;
    return (int16_t)((uint64_t)k << 5) < 0;
}

int main(void)
{
    /* Expected: "1 0 1 0". cl 19.51 /O1 or /O2 prints "0 1 0 1": the sign
       bit of k (bit 7, bit 15) instead of the bit the shift moves there. */
    printf("%d %d %d %d\n", bit2(4), bit2(-128), bit10(1024), bit10(-32768));
    return 0;
}
