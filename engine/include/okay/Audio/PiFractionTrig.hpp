#pragma once
// sin and cos of num * pi / den for whole numbers num and den, the same bits under every C library: for the decoders'
// fixed tables (MP3's synthesis and IMDCT cosines and windows, Vorbis's FFT twiddles). std::sin and std::cos differ
// between C libraries in their last bits, most where the true value is near 0 (MinGW's cos(pi/2) is 6.1230318e-17 as
// a float, glibc's 6.1232343e-17), and the OkayScript ports (okayscript/engine/audio/pi_trig.okay, the same steps)
// must give the tables the same bits as this C++ on every platform.
//
// The angle is reduced exactly in whole numbers: in steps of pi / (4 den), a full turn is 8 den steps and a quarter
// turn 2 den. What is left is an angle t in [0, pi/4] (past half a quarter turn, sin and cos swap), and its sine and
// cosine come from their Taylor series (1/n! as the nearest doubles), summed by Horner's rule in plain double
// arithmetic: no C library call, so every IEEE 754 machine gives the same bits (when the compiler does not fuse a
// multiply and an add, as in the compare tests). The terms left out are below 1e-19; a quarter or half turn gives
// exactly 0 and 1 (the C library's tiny values near 0 become 0). Written from the Taylor series and the quadrant identities. Our own code.
namespace okay {

namespace pi_trig_detail {
inline double SinSeries(double t) {
    const double z = t * t;
    double p = 2.8114572543455206e-15;
    p = -7.647163731819816e-13 + z * p;
    p = 1.6059043836821613e-10 + z * p;
    p = -2.505210838544172e-08 + z * p;
    p = 2.7557319223985893e-06 + z * p;
    p = -0.0001984126984126984 + z * p;
    p = 0.008333333333333333 + z * p;
    p = -0.16666666666666666 + z * p;
    return t + t * (z * p);
}
inline double CosSeries(double t) {
    const double z = t * t;
    double p = -1.5619206968586225e-16;
    p = 4.779477332387385e-14 + z * p;
    p = -1.1470745597729725e-11 + z * p;
    p = 2.08767569878681e-09 + z * p;
    p = -2.755731922398589e-07 + z * p;
    p = 2.48015873015873e-05 + z * p;
    p = -0.001388888888888889 + z * p;
    p = 0.041666666666666664 + z * p;
    p = -0.5 + z * p;
    return 1.0 + z * p;
}
} // namespace pi_trig_detail

// s = sin(num pi / den), c = cos(num pi / den); den > 0. A negated value is 0.0 - v, so an exact 0 stays +0.
inline void SinCosPiFraction(long long num, long long den, double& s, double& c) {
    const long long turn = 8 * den;
    long long q = (4 * num) % turn;
    if (q < 0) q += turn;
    const long long quad = q / (2 * den);
    const long long rem = q % (2 * den);
    const double kPi = 3.141592653589793;
    double sp, cp;   // sine and cosine of the angle within the quarter
    if (rem <= den) {
        const double t = (static_cast<double>(rem) * kPi) / (4.0 * static_cast<double>(den));
        sp = pi_trig_detail::SinSeries(t);
        cp = pi_trig_detail::CosSeries(t);
    } else {
        const double t = (static_cast<double>(2 * den - rem) * kPi) / (4.0 * static_cast<double>(den));
        sp = pi_trig_detail::CosSeries(t);
        cp = pi_trig_detail::SinSeries(t);
    }
    if (quad == 0) { s = sp; c = cp; }
    else if (quad == 1) { s = cp; c = 0.0 - sp; }
    else if (quad == 2) { s = 0.0 - sp; c = 0.0 - cp; }
    else { s = 0.0 - cp; c = sp; }
}
inline double SinPiFraction(long long num, long long den) {
    double s, c;
    SinCosPiFraction(num, den, s, c);
    return s;
}
inline double CosPiFraction(long long num, long long den) {
    double s, c;
    SinCosPiFraction(num, den, s, c);
    return c;
}

} // namespace okay
