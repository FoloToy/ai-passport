#include "instrument.h"
#include <assert.h>

int main(void)
{
    instrument_t v = {0};
    const int16_t a[] = {4096, 0, -8192}, w[] = {-640, 128, 0};
    accept_sample(&v, 10, a, w);
    assert(v.mg[0] == 500 && v.mg[1] == 0 && v.mg[2] == -1000);
    assert(v.dps[0] == -10 && v.dps[1] == 2 && v.dps[2] == 0);
    action(&v);
    const int16_t peak[] = {INT16_MIN, INT16_MAX, 0};
    accept_sample(&v, 30, peak, peak);
    assert(v.frozen && v.mg[2] == -1000 && v.dps[0] == -10);
    action(&v);
    accept_sample(&v, 50, peak, peak);
    assert(!v.frozen && v.mg[0] == -4000 && v.mg[1] == 3999);
    assert(v.dps[0] == -512 && v.dps[1] == 511);
    return 0;
}
