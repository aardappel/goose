/* Two loops over the same count, where nothing uses the sum: cl up to 19.51
   stops with "fatal error C1001: Internal compiler error" at /O1 and /O2. */
float least(long long n, const float *a, const float *b)
{
    float s = 0, m = 2.5f;
    for (long long i = 0; i < n; i++) s = s + a[i];
    for (long long i = 0; i < n; i++) m = b[i] < m ? b[i] : m;
    return m;
}

int main(void)
{
    float a[3] = { 1, 2, 3 }, b[3] = { 4, 0, 5 };
    return least(3, a, b) != 0;
}
