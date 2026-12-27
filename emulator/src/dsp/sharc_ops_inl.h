#pragma once

#include "dsp/sharc_core.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace x32::dsp::inl {

#if defined(__GNUC__) || defined(__clang__)
#ifdef X32_JIT_DYLIB
#define X32_HIDDEN __attribute__((visibility("hidden")))
#else
#define X32_HIDDEN
#endif
#define X32_INLINE __attribute__((always_inline)) inline
#define X32_NOINLINE __attribute__((noinline)) X32_HIDDEN inline
#define X32_NOINLINE_COLD __attribute__((noinline, cold)) X32_HIDDEN inline
#else
#define X32_HIDDEN
#define X32_INLINE inline
#define X32_NOINLINE inline
#define X32_NOINLINE_COLD inline
#endif
#ifdef X32_JIT_DYLIB
#define X32_JIT_INLINE X32_INLINE
#else
#define X32_JIT_INLINE inline
#endif

// ASTAT flag liveness bitmasks shared by JIT and sharc_ops_inl.h.
inline constexpr unsigned kFlagAlu = 1u;
inline constexpr unsigned kFlagMult = 2u;
inline constexpr unsigned kFlagShift = 4u;
inline constexpr unsigned kFlagAll = 7u;

// Bit-exact branchless IEEE-754 float predicates (identical to std::isinf / == 0 / signbit && != 0
// across all 2^32 float bit patterns, including +0.0, -0.0, +/-inf, and NaNs).
X32_INLINE std::uint32_t f32_bits(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    return u;
}
X32_NOINLINE_COLD bool aliased_any_multi(const std::uint64_t* mask,
                                         std::uint32_t w0, std::uint32_t w1,
                                         std::uint64_t lo_m, std::uint64_t hi_m) {
    if ((mask[w0] & lo_m) != 0ull || (mask[w1] & hi_m) != 0ull) return true;
    for (std::uint32_t w = w0 + 1u; w < w1; ++w) {
        if (mask[w] != 0ull) return true;
    }
    return false;
}

X32_INLINE bool aliased_any(const std::uint64_t* mask,
                            std::uint32_t lo, std::uint32_t hi) {
    const std::uint32_t b0 = (lo - SharcCore::kRamBase) >> 10;
    const std::uint32_t b1 = (hi - SharcCore::kRamBase) >> 10;
    const std::uint32_t w0 = b0 >> 6, w1 = b1 >> 6;
    const std::uint64_t lo_m = ~0ull << (b0 & 63u);
    const std::uint64_t hi_m = ~0ull >> (63u - (b1 & 63u));
    if (__builtin_expect(w0 == w1, 1)) return (mask[w0] & (lo_m & hi_m)) != 0ull;
    return aliased_any_multi(mask, w0, w1, lo_m, hi_m);
}

X32_INLINE bool lin_span_ok(std::int64_t lo, std::int64_t hi,
                            bool wr, const std::uint64_t* mask) {
    if (__builtin_expect(lo < 0x80000ll || hi >= 0x100000ll, 0)) return false;
    if (wr && __builtin_expect(aliased_any(mask, static_cast<std::uint32_t>(lo),
                                           static_cast<std::uint32_t>(hi)), 0)) {
        return false;
    }
    return true;
}

X32_INLINE bool circ_buf_ok(std::uint32_t breg, std::uint32_t lreg, std::uint32_t ireg,
                            std::int64_t p1, bool m_ok, bool wr,
                            const std::uint64_t* mask) {
    const std::int64_t cb = static_cast<std::int64_t>(breg);
    const std::int64_t cl = static_cast<std::int64_t>(lreg);
    if (__builtin_expect(cb < 0x80000ll || cl <= 0ll || cb + cl + p1 > 0x100000ll ||
                         ireg < breg || static_cast<std::int64_t>(ireg) >= cb + cl || !m_ok, 0)) {
        return false;
    }
    if (wr && __builtin_expect(aliased_any(mask, breg,
                                           static_cast<std::uint32_t>(cb + cl - 1ll + p1)), 0)) {
        return false;
    }
    return true;
}

X32_INLINE bool aliased_word(const std::uint64_t* mask, std::uint32_t addr) {
    const std::uint32_t b = (addr - SharcCore::kRamBase) >> 10;
    return (mask[b >> 6] & (1ull << (b & 63u))) != 0ull;
}

X32_INLINE bool f32_is_zero(std::uint32_t u) {
    return (u & 0x7FFFFFFFu) == 0u;
}
X32_INLINE bool f32_is_inf(std::uint32_t u) {
    return (u & 0x7FFFFFFFu) == 0x7F800000u;
}
X32_INLINE bool f32_is_neg_nonzero(std::uint32_t u) {
    return u > 0x80000000u;
}

X32_JIT_INLINE float fast_ldexpf(float fx, std::int32_t exp) {
    std::uint32_t u;
    std::memcpy(&u, &fx, 4);
    const std::uint32_t e = (u >> 23) & 0xFFu;
    const std::int64_t ne = static_cast<std::int64_t>(e) + static_cast<std::int64_t>(exp);
    if (__builtin_expect(e != 0u && e != 0xFFu && ne > 0 && ne < 0xFF, 1)) {
        u = (u & 0x807FFFFFu) | (static_cast<std::uint32_t>(ne) << 23);
        float r;
        std::memcpy(&r, &u, 4);
        return r;
    }
    if ((u & 0x7FFFFFFFu) == 0u) return fx;
    return std::ldexp(fx, exp);
}

X32_JIT_INLINE double fast_ldexp(double dx, std::int32_t exp) {
    std::uint64_t u;
    std::memcpy(&u, &dx, 8);
    const std::uint32_t e = static_cast<std::uint32_t>((u >> 52) & 0x7FFu);
    const std::int64_t ne = static_cast<std::int64_t>(e) + static_cast<std::int64_t>(exp);
    if (__builtin_expect(e != 0u && e != 0x7FFu && ne > 0 && ne < 0x7FF, 1)) {
        u = (u & 0x800FFFFFFFFFFFFFull) | (static_cast<std::uint64_t>(ne) << 52);
        double r;
        std::memcpy(&r, &u, 8);
        return r;
    }
    if ((u & 0x7FFFFFFFFFFFFFFFull) == 0ull) return dx;
    return std::ldexp(dx, exp);
}

inline std::int32_t sign_extend(std::uint64_t v, unsigned bits) {
    const std::uint64_t sign = 1ull << (bits - 1);
    return static_cast<std::int32_t>((v ^ sign) - sign);
}

inline std::uint32_t bitrev32(std::uint32_t v) {
    v = ((v & 0x55555555u) << 1) | ((v >> 1) & 0x55555555u);
    v = ((v & 0x33333333u) << 2) | ((v >> 2) & 0x33333333u);
    v = ((v & 0x0F0F0F0Fu) << 4) | ((v >> 4) & 0x0F0F0F0Fu);
    v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    return (v << 16) | (v >> 16);
}

inline unsigned popcount32(std::uint32_t v) {
#if defined(__GNUC__) || defined(__clang__)
    return static_cast<unsigned>(__builtin_popcount(v));
#else
    unsigned c = 0;
    while (v) { v &= v - 1; ++c; }
    return c;
#endif
}

inline std::uint32_t internal_addr(std::uint32_t a) {
    return (a & 0x7FFFFu) | 0x80000u;
}

inline void mr_set(SharcCore::MrAcc& acc, std::int64_t prod) {
    acc.lo = static_cast<std::uint64_t>(prod);
    acc.hi = (prod < 0) ? -1 : 0;
}

inline void mr_add(SharcCore::MrAcc& acc, std::int64_t prod) {
    const std::uint64_t old_lo = acc.lo;
    acc.lo += static_cast<std::uint64_t>(prod);
    const std::int32_t carry = (acc.lo < old_lo) ? 1 : 0;
    const std::int32_t p_hi = (prod < 0) ? -1 : 0;
    acc.hi = static_cast<std::int16_t>(static_cast<std::int32_t>(acc.hi) +
                                        p_hi + carry);
}

inline void mr_sub(SharcCore::MrAcc& acc, std::int64_t prod) {
    const std::uint64_t old_lo = acc.lo;
    const std::uint64_t u = static_cast<std::uint64_t>(prod);
    acc.lo = old_lo - u;
    const std::int32_t borrow = (old_lo < u) ? 1 : 0;
    const std::int32_t p_hi = (prod < 0) ? -1 : 0;
    acc.hi = static_cast<std::int16_t>(static_cast<std::int32_t>(acc.hi) -
                                        p_hi - borrow);
}

inline SharcCore::MrAcc mr_rounded(const SharcCore::MrAcc& acc) {
    SharcCore::MrAcc res = acc;
    const std::uint64_t old_lo = res.lo;
    res.lo += 0x80000000ull;
    if (res.lo < old_lo) ++res.hi;
    return res;
}

inline std::uint32_t mr_sat_mr1(const SharcCore::MrAcc& acc) {
    const std::int16_t expected_hi = (acc.lo >> 63) ? -1 : 0;
    if (acc.hi != expected_hi) {
        return (acc.hi >= 0) ? 0x7FFFFFFFu : 0x80000000u;
    }
    return static_cast<std::uint32_t>(acc.lo >> 32);
}

inline void mr_add_80(SharcCore::MrAcc& acc, std::uint64_t plo,
                      std::int16_t phi) {
    const std::uint64_t old_lo = acc.lo;
    acc.lo += plo;
    const std::int32_t carry = (acc.lo < old_lo) ? 1 : 0;
    acc.hi = static_cast<std::int16_t>(static_cast<std::int32_t>(acc.hi) +
                                        static_cast<std::int32_t>(phi) + carry);
}

inline void mr_sub_80(SharcCore::MrAcc& acc, std::uint64_t plo,
                      std::int16_t phi) {
    const std::uint64_t old_lo = acc.lo;
    acc.lo = old_lo - plo;
    const std::int32_t borrow = (old_lo < plo) ? 1 : 0;
    acc.hi = static_cast<std::int16_t>(static_cast<std::int32_t>(acc.hi) -
                                        static_cast<std::int32_t>(phi) - borrow);
}

// Fractional signed*signed multiply with unbiased convergent rounding + -1*-1 saturation.
inline std::uint32_t ssfr_round32(std::uint32_t xmu, std::uint32_t ymu,
                                  std::int64_t prod, bool& mv, bool& mn) {
    if (xmu == 0x80000000u && ymu == 0x80000000u) {
        mv = true;
        mn = false;
        return 0x7FFFFFFFu;
    }
    mv = false;
    const std::uint64_t uprod = static_cast<std::uint64_t>(prod) << 1;
    const std::uint32_t lo = static_cast<std::uint32_t>(uprod);
    std::uint64_t rprod = uprod + 0x80000000ull;
    if (lo == 0x80000000u) rprod &= ~0x100000000ull;
    const std::uint32_t res = static_cast<std::uint32_t>(rprod >> 32);
    mn = (res & 0x80000000u) != 0;
    return res;
}

X32_INLINE void exec_fixed_mult(unsigned op, std::uint32_t x32, std::uint32_t y32,
                                SharcCore::MrAcc& mf, SharcCore::MrAcc& mb,
                                std::uint32_t& st, bool update_flags,
                                std::uint32_t& res_out, bool& wrote_rn) {
    const bool b7 = (op & 0x80) != 0;
    const bool b6 = (op & 0x40) != 0;
    const bool y_signed = (op & 0x20) != 0;
    const bool x_signed = (op & 0x10) != 0;
    const bool frac = (op & 0x08) != 0;
    const bool rnd = (op & 0x01) != 0;
    const unsigned flavor = (op >> 1) & 3;
    const bool prod_signed = x_signed || y_signed;

    std::uint64_t uprod = 0;
    if (!x_signed && !y_signed) {
        uprod = static_cast<std::uint64_t>(x32) * static_cast<std::uint64_t>(y32);
    } else {
        const std::int64_t xv = x_signed
            ? static_cast<std::int64_t>(static_cast<std::int32_t>(x32))
            : static_cast<std::int64_t>(x32);
        const std::int64_t yv = y_signed
            ? static_cast<std::int64_t>(static_cast<std::int32_t>(y32))
            : static_cast<std::int64_t>(y32);
        uprod = static_cast<std::uint64_t>(xv * yv);
    }
    const bool p_neg = prod_signed && (x32 != 0 && y32 != 0) &&
                       ((x_signed && (x32 & 0x80000000u) != 0) !=
                        (y_signed && (y32 & 0x80000000u) != 0));
    const std::int32_t ext64 = p_neg ? -1 : 0;
    const std::uint64_t plo = frac ? (uprod << 1) : uprod;
    const std::int16_t phi = frac
        ? static_cast<std::int16_t>((ext64 * 2) + static_cast<int>(uprod >> 63))
        : static_cast<std::int16_t>(ext64);
    const bool ss_sat = frac && x_signed && y_signed &&
                        x32 == 0x80000000u && y32 == 0x80000000u;

    bool mn = false, mv = false;
    wrote_rn = false;
    res_out = 0;

    if (!b7 && b6) {
        if (flavor == 0) {
            wrote_rn = true;
            if (frac) {
                if (ss_sat) {
                    res_out = 0x7FFFFFFFu;
                    mv = true;
                    mn = false;
                } else {
                    std::uint64_t rplo = plo;
                    if (rnd) {
                        const std::uint32_t lo32 = static_cast<std::uint32_t>(rplo);
                        rplo += 0x80000000ull;
                        if (lo32 == 0x80000000u) rplo &= ~0x100000000ull;
                    }
                    res_out = static_cast<std::uint32_t>(rplo >> 32);
                    mv = false;
                    mn = prod_signed && ((res_out & 0x80000000u) != 0);
                }
            } else {
                res_out = static_cast<std::uint32_t>(plo);
                if (prod_signed) {
                    const std::int64_t sfull = static_cast<std::int64_t>(plo);
                    mn = (sfull < 0);
                    mv = (sfull != static_cast<std::int64_t>(static_cast<std::int32_t>(res_out)));
                } else {
                    mn = false;
                    mv = (plo >> 32) != 0;
                }
            }
        } else {
            SharcCore::MrAcc& tgt = (flavor == 2) ? mb : mf;
            tgt.lo = plo;
            tgt.hi = phi;
            if (frac && rnd && !ss_sat) {
                tgt = mr_rounded(tgt);
                tgt.lo &= 0xFFFFFFFF00000000ull;
            }
            mn = (tgt.hi < 0);
            mv = (tgt.hi != static_cast<std::int16_t>((tgt.lo >> 63) ? -1 : 0));
        }
    } else {
        const bool use_b = (flavor == 1 || flavor == 3);
        const bool is_sub = b6;
        SharcCore::MrAcc& acc = use_b ? mb : mf;
        auto apply = [&](SharcCore::MrAcc& dst) {
            if (is_sub) mr_sub_80(dst, plo, phi);
            else mr_add_80(dst, plo, phi);
        };
        if (flavor < 2) {
            SharcCore::MrAcc tmp = acc;
            apply(tmp);
            if (frac && rnd) tmp = mr_rounded(tmp);
            res_out = frac ? static_cast<std::uint32_t>(tmp.lo >> 32)
                           : static_cast<std::uint32_t>(tmp.lo);
            wrote_rn = true;
            mn = (tmp.hi < 0);
            mv = (tmp.hi != static_cast<std::int16_t>((tmp.lo >> 63) ? -1 : 0));
            if (!frac) {
                if (prod_signed) {
                    mv = mv || (static_cast<std::int64_t>(tmp.lo) !=
                                static_cast<std::int64_t>(static_cast<std::int32_t>(res_out)));
                } else {
                    mv = mv || ((tmp.lo >> 32) != 0);
                }
            }
        } else {
            apply(acc);
            if (frac && rnd) {
                acc = mr_rounded(acc);
                acc.lo &= 0xFFFFFFFF00000000ull;
            }
            mn = (acc.hi < 0);
            mv = (acc.hi != static_cast<std::int16_t>((acc.lo >> 63) ? -1 : 0));
        }
    }

    if (update_flags) {
        st &= ~((1u << 6) | (1u << 7));
        if (mn) st |= 1u << 6;
        if (mv) st |= 1u << 7;
    }
}

X32_INLINE std::uint32_t exec_basic_shift(unsigned op, std::uint32_t x32,
                                          std::int32_t sh, std::uint32_t prev_rn,
                                          std::uint32_t& st, bool update_flags) {
    const std::uint32_t ush = (sh < 0) ? (0u - static_cast<std::uint32_t>(sh))
                                       : static_cast<std::uint32_t>(sh);
    std::uint32_t v = 0;
    bool sv = false;
    if (op == 0x00 || op == 0x20) {
        v = (sh >= 0) ? (ush >= 32u ? 0u : (x32 << ush))
                      : (ush >= 32u ? 0u : (x32 >> ush));
        if (sh > 0 && x32 != 0u && (ush >= 32u || (x32 >> (32u - ush)) != 0u)) {
            sv = true;
        }
    } else if (op == 0x04 || op == 0x24) {
        if (sh >= 0) {
            v = (ush >= 32u) ? 0u : (x32 << ush);
            if (sh > 0) {
                if (ush >= 32u) sv = (x32 != 0u);
                else sv = ((static_cast<std::int32_t>(v) >> ush) != static_cast<std::int32_t>(x32));
            }
        } else {
            const std::int32_t sx = static_cast<std::int32_t>(x32);
            v = (ush >= 32u) ? (sx < 0 ? 0xFFFFFFFFu : 0u)
                             : static_cast<std::uint32_t>(sx >> ush);
        }
    } else { // ROT (0x08)
        const unsigned rot = ush & 31u;
        if (sh >= 0) v = rot ? ((x32 << rot) | (x32 >> (32u - rot))) : x32;
        else v = rot ? ((x32 >> rot) | (x32 << (32u - rot))) : x32;
    }
    const std::uint32_t res = (op == 0x20 || op == 0x24) ? (prev_rn | v) : v;
    if (update_flags) {
        st &= ~((1u << 11) | (1u << 12));
        if (sv) st |= 1u << 11;
        if (res == 0u) st |= 1u << 12;
    }
    return res;
}

X32_NOINLINE_COLD std::uint32_t exec_logb_slow(float fx, bool& ovf) {
    if (fx == 0.0f) {
        ovf = true;
        return 0x80000000u;
    }
    if (std::isinf(fx)) {
        ovf = true;
        return 0x7FFFFFFFu;
    }
    int e = 0;
    std::frexp(fx, &e);
    ovf = std::isnan(fx);
    return static_cast<std::uint32_t>(e - 1);
}

X32_JIT_INLINE std::uint32_t exec_logb(float fx, bool& ovf) {
    const std::uint32_t u = f32_bits(fx);
    const std::uint32_t e = (u >> 23) & 0xFFu;
    if (__builtin_expect(e != 0u && e != 0xFFu, 1)) {
        ovf = false;
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(e) - 127);
    }
    return exec_logb_slow(fx, ovf);
}

inline int lirptl_bit(unsigned vec) {
    if (vec >= 17 && vec <= 24) return static_cast<int>(vec - 17);
    if (vec == 28) return 8;
    if (vec == 29) return 9;
    return -1;
}

inline std::uint32_t exec_fext_fdep(unsigned op, std::uint32_t x32,
                                    unsigned pos, unsigned len,
                                    std::uint32_t prev_rn,
                                    std::uint32_t& lane_astat) {
    const std::uint32_t mask =
        len >= 32 ? 0xFFFFFFFFu : (len == 0 ? 0u : ((1u << len) - 1u));
    const bool se = (op == 0x48 || op == 0x4C || op == 0x6C);
    std::uint32_t v;
    if (op == 0x40 || op == 0x48) {
        v = pos >= 32 ? 0u : ((x32 >> pos) & mask);
        if (se && len > 0 && len < 32 && (v & (1u << (len - 1)))) {
            v |= ~mask;
        }
    } else {
        std::uint32_t f = x32 & mask;
        if (se && len > 0 && len < 32 && (f & (1u << (len - 1)))) {
            f |= ~mask;
        }
        v = pos >= 32 ? 0u : (f << pos);
        if (!se) {
            v &= pos >= 32 ? 0u : (mask << pos);
        }
        if (op == 0x64 || op == 0x6C) {
            v |= prev_rn;
        }
    }
    lane_astat &= ~((1u << 12) | (1u << 13));
    if (!v) lane_astat |= 1u << 12;
    return v;
}

// ---------------------------------------------------------------------------
// Fast inline memory / DAG / condition helpers (debug_active() == false path)

inline std::uint32_t slow_read_dm(const SharcCore& c, std::uint32_t addr) {
#ifdef X32_JIT_DYLIB
    return c.jit_cb->read_dm_slow(&c, addr);
#else
    return c.read_dm_slow(addr);
#endif
}

inline void slow_write_dm(SharcCore& c, std::uint32_t addr, std::uint32_t v) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->write_dm_slow(&c, addr, v);
#else
    c.write_dm_slow(addr, v);
#endif
}

inline std::uint64_t slow_read_pm(const SharcCore& c, std::uint32_t addr) {
#ifdef X32_JIT_DYLIB
    return c.jit_cb->read_pm(&c, addr);
#else
    return c.read_pm(addr);
#endif
}

inline void slow_write_pm(SharcCore& c, std::uint32_t addr, std::uint64_t v) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->write_pm(&c, addr, v);
#else
    c.write_pm(addr, v);
#endif
}

inline void slow_invalidate_pm_for_dm(const SharcCore& c, std::uint32_t addr) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->invalidate_pm_for_dm(&c, addr);
#else
    c.invalidate_pm_for_dm(addr);
#endif
}

inline void slow_set_mode1(SharcCore& c, std::uint32_t v) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->set_mode1(&c, v);
#else
    c.set_mode1(v);
#endif
}

inline std::uint64_t slow_get_ureg(const SharcCore& c, unsigned ureg) {
#ifdef X32_JIT_DYLIB
    return c.jit_cb->get_ureg(&c, ureg);
#else
    return c.get_ureg(ureg);
#endif
}

inline void slow_set_ureg(SharcCore& c, unsigned ureg, std::uint64_t v) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->set_ureg(&c, ureg, v);
#else
    c.set_ureg(ureg, v);
#endif
}

inline void slow_mem_load_ureg(SharcCore& c, bool pm_bus, std::uint32_t addr, unsigned ureg) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->mem_load_ureg(&c, pm_bus, addr, ureg);
#else
    c.mem_load_ureg(pm_bus, addr, ureg);
#endif
}

inline void slow_mem_store_ureg(SharcCore& c, bool pm_bus, std::uint32_t addr, unsigned ureg) {
#ifdef X32_JIT_DYLIB
    c.jit_cb->mem_store_ureg(&c, pm_bus, addr, ureg);
#else
    c.mem_store_ureg(pm_bus, addr, ureg);
#endif
}

X32_NOINLINE_COLD std::uint32_t jit_read_dm0_slow(const SharcCore& c,
                                                   std::uint32_t addr) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         0)) {
        return c.dm[addr];
    }
    if (addr >= SharcCore::kSdramBase &&
        addr < SharcCore::kSdramBase + SharcCore::kSdramWords &&
        !c.sdram.empty()) {
        return c.sdram[addr - SharcCore::kSdramBase];
    }
    return slow_read_dm(c, addr);
}

X32_NOINLINE_COLD std::uint32_t jit_read_pm32_slow(const SharcCore& c,
                                                    std::uint32_t addr) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         0)) {
        return c.dm[addr];
    }
    if (addr >= SharcCore::kSdramBase &&
        addr < SharcCore::kSdramBase + SharcCore::kSdramWords &&
        !c.sdram.empty()) {
        return c.sdram[addr - SharcCore::kSdramBase];
    }
    return static_cast<std::uint32_t>(slow_read_pm(c, addr));
}

X32_NOINLINE_COLD void jit_invalidate_pm_cold(const SharcCore& c,
                                              std::uint32_t addr) {
    slow_invalidate_pm_for_dm(c, addr);
}

X32_NOINLINE_COLD void jit_write_dm0_slow(SharcCore& c, std::uint32_t addr,
                                          std::uint32_t value) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         0)) {
        c.dm[addr] = value;
        if (__builtin_expect(c.dm_page_aliased[addr >> SharcCore::kPageShift], 0)) {
            slow_invalidate_pm_for_dm(c, addr);
        }
        return;
    }
    if (addr >= SharcCore::kSdramBase &&
        addr < SharcCore::kSdramBase + SharcCore::kSdramWords &&
        !c.sdram.empty()) {
        c.sdram[addr - SharcCore::kSdramBase] = value;
        return;
    }
    slow_write_dm(c, addr, value);
    if (__builtin_expect(c.imdw_pending, 0)) {
        c.imdw = (c.dm[0x30024] >> 9) & 0xFu;
        c.imdw_pending = false;
    }
}

X32_NOINLINE_COLD void jit_write_pm32_slow(SharcCore& c, std::uint32_t addr,
                                            std::uint32_t value) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         0)) {
        c.dm[addr] = value;
        if (__builtin_expect(c.dm_page_aliased[addr >> SharcCore::kPageShift], 0)) {
            slow_invalidate_pm_for_dm(c, addr);
        }
        return;
    }
    if (addr >= SharcCore::kSdramBase &&
        addr < SharcCore::kSdramBase + SharcCore::kSdramWords &&
        !c.sdram.empty()) {
        c.sdram[addr - SharcCore::kSdramBase] = value;
        return;
    }
    slow_write_pm(c, addr, value);
    if (__builtin_expect(c.imdw_pending, 0)) {
        c.imdw = (c.dm[0x30024] >> 9) & 0xFu;
        c.imdw_pending = false;
    }
}

X32_INLINE std::uint32_t jit_read_dm(const SharcCore& c, std::uint32_t addr) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         1)) {
        return c.dm[addr];
    }
    return jit_read_dm0_slow(c, addr);
}

X32_INLINE void jit_write_dm(SharcCore& c, std::uint32_t addr, std::uint32_t value) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         1)) {
        c.dm[addr] = value;
        if (__builtin_expect(c.dm_page_aliased[addr >> SharcCore::kPageShift], 0)) {
            jit_invalidate_pm_cold(c, addr);
        }
        return;
    }
    jit_write_dm0_slow(c, addr, value);
}

X32_INLINE std::uint32_t jit_read_pm32(const SharcCore& c, std::uint32_t addr) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         1)) {
        return c.dm[addr];
    }
    return jit_read_pm32_slow(c, addr);
}

X32_INLINE void jit_write_pm32(SharcCore& c, std::uint32_t addr, std::uint32_t value) {
    if (__builtin_expect(!c.imdw && addr >= SharcCore::kRamBase &&
                             addr < SharcCore::kMemWords,
                         1)) {
        c.dm[addr] = value;
        if (__builtin_expect(c.dm_page_aliased[addr >> SharcCore::kPageShift], 0)) {
            jit_invalidate_pm_cold(c, addr);
        }
        return;
    }
    jit_write_pm32_slow(c, addr, value);
}

X32_INLINE std::uint32_t jit_read_dm0(const SharcCore& c,
                                      const std::uint32_t* __restrict dm,
                                      std::uint32_t addr) {
    if (__builtin_expect(addr - SharcCore::kRamBase <
                             SharcCore::kMemWords - SharcCore::kRamBase,
                         1)) {
        return dm[addr];
    }
    return jit_read_dm0_slow(c, addr);
}

X32_INLINE std::uint32_t jit_rd_raw(const std::uint32_t* __restrict dm,
                                    std::uint32_t addr) {
    return dm[addr];
}

X32_INLINE void jit_wr_raw(std::uint32_t* __restrict dm,
                           std::uint32_t addr, std::uint32_t value) {
    dm[addr] = value;
}

X32_INLINE void jit_write_dm0(SharcCore& c, std::uint32_t* __restrict dm,
                              const std::uint8_t* __restrict aliased,
                              std::uint32_t addr, std::uint32_t value) {
    if (__builtin_expect(addr - SharcCore::kRamBase <
                             SharcCore::kMemWords - SharcCore::kRamBase,
                         1)) {
        dm[addr] = value;
        if (__builtin_expect(aliased[addr >> SharcCore::kPageShift], 0)) {
            jit_invalidate_pm_cold(c, addr);
        }
        return;
    }
    jit_write_dm0_slow(c, addr, value);
}

X32_INLINE std::uint32_t jit_read_pm32_0(const SharcCore& c,
                                        const std::uint32_t* __restrict dm,
                                        std::uint32_t addr) {
    if (__builtin_expect(addr - SharcCore::kRamBase <
                             SharcCore::kMemWords - SharcCore::kRamBase,
                         1)) {
        return dm[addr];
    }
    return jit_read_pm32_slow(c, addr);
}

X32_INLINE void jit_write_pm32_0(SharcCore& c, std::uint32_t* __restrict dm,
                                const std::uint8_t* __restrict aliased,
                                std::uint32_t addr, std::uint32_t value) {
    if (__builtin_expect(addr - SharcCore::kRamBase <
                             SharcCore::kMemWords - SharcCore::kRamBase,
                         1)) {
        dm[addr] = value;
        if (__builtin_expect(aliased[addr >> SharcCore::kPageShift], 0)) {
            jit_invalidate_pm_cold(c, addr);
        }
        return;
    }
    jit_write_pm32_slow(c, addr, value);
}

X32_NOINLINE_COLD std::uint32_t post_mod_cbuf_div(std::uint32_t v,
                                                  std::uint32_t base,
                                                  std::uint32_t len,
                                                  bool neg_delta) {
    if (!neg_delta) {
        return base + ((v - base) % len);
    }
    const std::uint32_t dist = base - v;
    return base + len - 1 - ((dist - 1) % len);
}

X32_NOINLINE std::uint32_t post_mod_cbuf_slow(const SharcCore& c, unsigned i,
                                              std::uint32_t v,
                                              std::uint32_t delta,
                                              bool force_cbuf) {
    if (force_cbuf || (c.mode1 & (1u << 24))) {
        const std::uint32_t len = c.lreg[i];
        const std::uint32_t base = c.breg[i];
        const std::int32_t d = static_cast<std::int32_t>(delta);
        if (d >= 0 && v >= base + len) {
            v -= len;
            if (__builtin_expect(v >= base + len, 0)) {
                v = post_mod_cbuf_div(v, base, len, false);
            }
        } else if (d < 0 && v < base) {
            v += len;
            if (__builtin_expect(v < base, 0)) {
                v = post_mod_cbuf_div(v, base, len, true);
            }
        }
    }
    return v;
}

X32_INLINE std::uint32_t rfu(std::uint64_t v) { return static_cast<std::uint32_t>(v); }
X32_INLINE std::uint32_t rfu(std::uint32_t v) { return v; }
X32_INLINE std::uint32_t rfu(float v) { std::uint32_t u; std::memcpy(&u, &v, 4); return u; }
X32_INLINE void rfw(std::uint64_t& d, std::uint32_t v) { d = v; }
X32_INLINE void rfw(std::uint32_t& d, std::uint32_t v) { d = v; }
X32_INLINE void rfw(float& d, std::uint32_t v) { std::memcpy(&d, &v, 4); }

// Element types for JitRegs: both look like a 32-bit word to the generated code.
struct RegI {
    std::uint32_t v;
    X32_INLINE operator std::uint32_t() const { return v; }
    X32_INLINE RegI& operator=(std::uint64_t x) { v = static_cast<std::uint32_t>(x); return *this; }
};
struct RegF {
    float v;
    X32_INLINE operator std::uint32_t() const { return rfu(v); }
    X32_INLINE RegF& operator=(std::uint64_t x) { rfw(v, static_cast<std::uint32_t>(x)); return *this; }
};
X32_INLINE std::uint32_t rfu(const RegI& e) { return e.v; }
X32_INLINE std::uint32_t rfu(const RegF& e) { return rfu(e.v); }
X32_INLINE void rfw(RegI& d, std::uint32_t v) { d.v = v; }
X32_INLINE void rfw(RegF& d, std::uint32_t v) { rfw(d.v, v); }

// Local copy of the DSP registers a translated block uses, so the compiler can hold them
// in host registers instead of reloading them around every memory access.
template <class T>
struct JitRegs {
    T r[16], s[16];
    std::uint32_t ireg[16], mreg[16], lreg[16], breg[16];
    // Window an index stays in without wrapping: [cbase, cbase + clen). Linear addressing
    // is the whole address space, so one compare covers both modes.
    std::uint32_t cbase[16], clen[16];
    std::uint32_t astat, astaty, mode1;
    X32_INLINE void window(unsigned i) {
        const bool circ = lreg[i] != 0 && (mode1 & (1u << 24)) != 0;
        cbase[i] = circ ? breg[i] : 0u;
        clen[i] = circ ? lreg[i] : 0xFFFFFFFFu;
    }
    SharcCore::MrAcc mrf, mrb, msf, msb;
};

X32_NOINLINE std::uint32_t post_mod_wrap(std::uint32_t v, std::uint32_t base,
                                         std::uint32_t len, std::uint32_t delta) {
    if (len == 0 || len == 0xFFFFFFFFu) return v;
    if (static_cast<std::int32_t>(delta) >= 0) {
        if (v < base + len) return v;
        v -= len;
        if (__builtin_expect(v >= base + len, 0)) v = post_mod_cbuf_div(v, base, len, false);
    } else if (v < base) {
        v += len;
        if (__builtin_expect(v < base, 0)) v = post_mod_cbuf_div(v, base, len, true);
    }
    return v;
}

template <class T>
X32_INLINE void post_mod_fast(JitRegs<T>& q, unsigned i, std::uint32_t delta,
                              bool force_cbuf = false) {
    std::uint32_t v = q.ireg[i] + delta;
    const std::uint32_t base = force_cbuf ? q.breg[i] : q.cbase[i];
    const std::uint32_t len = force_cbuf ? q.lreg[i] : q.clen[i];
    if (__builtin_expect(v - base >= len, 0)) v = post_mod_wrap(v, base, len, delta);
    q.ireg[i] = v;
}

template <class T>
X32_INLINE void post_mod_lin(JitRegs<T>& q, unsigned i, std::uint32_t delta,
                             bool = false) {
    q.ireg[i] += delta;
}

X32_INLINE void jit_pop_loop_inline(SharcCore& c) {
    if (__builtin_expect(c.loops.empty(), 0)) return;
    const std::size_t idx = c.loops.back().pcs;
    c.pcstack.resize(idx);
    c.loops.pop_back();
    if (__builtin_expect(c.has_cond_loop, 0)) {
        c.refresh_cond_loop();
    }
}

X32_INLINE void post_mod_fast(SharcCore& c, unsigned i, std::uint32_t delta,
                              bool force_cbuf = false) {
    std::uint32_t v = c.ireg[i] + delta;
    if (__builtin_expect(c.lreg[i] != 0, 0)) {
        v = post_mod_cbuf_slow(c, i, v, delta, force_cbuf);
    }
    c.ireg[i] = v;
}

inline bool cond_eval(const SharcCore& c, unsigned cond, std::uint32_t astat_v) {
    if (cond == 0x1F) return true;
    const bool az = (astat_v & 0x01) != 0;
    const bool av = (astat_v & 0x02) != 0;
    const bool an = (astat_v & 0x04) != 0;
    const bool ac = (astat_v & 0x08) != 0;
    const bool lt = an != av;
    const bool mn = (astat_v & (1u << 6)) != 0;
    const bool mv = (astat_v & (1u << 7)) != 0;
    const bool sv = (astat_v & (1u << 11)) != 0;
    const bool sz = (astat_v & (1u << 12)) != 0;
    const bool btf = (astat_v & (1u << 18)) != 0;
    bool v;
    switch (cond & 0xF) {
    case 0x0: v = az; break;
    case 0x1: v = lt; break;
    case 0x2: v = lt || az; break;
    case 0x3: v = ac; break;
    case 0x4: v = av; break;
    case 0x5: v = mv; break;
    case 0x6: v = mn; break;
    case 0x7: v = sv; break;
    case 0x8: v = sz; break;
    case 0x9: v = (c.flags & 1u) != 0; break;
    case 0xA: v = (c.flags & 2u) != 0; break;
    case 0xB: v = (c.flags & 4u) != 0; break;
    case 0xC: v = (c.flags & 8u) != 0; break;
    case 0xD: v = btf; break;
    case 0xE: v = false; break;
    default:
        if (cond == 0x0F) return c.loops.empty() ? false : c.loops.back().count != 1;
        return true;
    }
    return (cond & 0x10) ? !v : v;
}

template <unsigned Cond>
X32_INLINE bool cond_eval_c(const SharcCore& c, std::uint32_t astat_v) {
    if constexpr (Cond == 0x1F) return true;
    else return cond_eval(c, Cond, astat_v);
}

// ---------------------------------------------------------------------------
// Register-file compute helpers (shared by interpreter and JIT)

template <bool PeY, unsigned FlagMask = kFlagAll, class Core>
X32_JIT_INLINE void compute_cu7(Core& c, unsigned rs, unsigned rm, unsigned ra,
                        unsigned xm, unsigned ym, unsigned xa, unsigned ya) {
    auto* const rf = PeY ? c.s : c.r;
    float fxm = 0, fym = 0, fxa = 0, fya = 0;
    const std::uint32_t xmu = rfu(rf[xm]);
    const std::uint32_t ymu = rfu(rf[ym]);
    const std::uint32_t xau = rfu(rf[xa]);
    const std::uint32_t yau = rfu(rf[ya]);
    std::memcpy(&fxm, &xmu, 4);
    std::memcpy(&fym, &ymu, 4);
    std::memcpy(&fxa, &xau, 4);
    std::memcpy(&fya, &yau, 4);
    const float prod = fxm * fym;
    const float sum = fxa + fya;
    const float dif = fxa - fya;
    std::uint32_t pu = 0, su = 0, du = 0;
    std::memcpy(&pu, &prod, 4);
    std::memcpy(&su, &sum, 4);
    std::memcpy(&du, &dif, 4);
    rfw(rf[rm], pu);
    rfw(rf[ra], su);
    rfw(rf[rs], du);
    if constexpr ((FlagMask & (kFlagAlu | kFlagMult)) != 0) {
        std::uint32_t& st = PeY ? c.astaty : c.astat;
        constexpr std::uint32_t clr =
            ((FlagMask & kFlagMult) ? ((1u << 6) | (1u << 7)) : 0u) |
            ((FlagMask & kFlagAlu) ? 0x0Fu : 0u);
        st &= ~clr;
        if constexpr ((FlagMask & kFlagMult) != 0) {
            if (f32_is_neg_nonzero(pu)) st |= 1u << 6;
            if (f32_is_inf(pu)) st |= 1u << 7;
        }
        if constexpr ((FlagMask & kFlagAlu) != 0) {
            if (f32_is_zero(su) || f32_is_zero(du)) st |= 0x01u;
            if (f32_is_inf(su) || f32_is_inf(du)) st |= 0x02u;
            if (f32_is_neg_nonzero(su) || f32_is_neg_nonzero(du)) st |= 0x04u;
        }
    }
}

template <bool PeY, unsigned FlagMask = kFlagAll, class Core>
X32_JIT_INLINE void compute_cu6(Core& c, unsigned rs, unsigned rm, unsigned ra,
                        unsigned xm, unsigned ym, unsigned xa, unsigned ya) {
    auto* const rf = PeY ? c.s : c.r;
    const std::uint32_t xmu = rfu(rf[xm]);
    const std::uint32_t ymu = rfu(rf[ym]);
    const std::uint32_t xau = rfu(rf[xa]);
    const std::uint32_t yau = rfu(rf[ya]);
    const std::int64_t prod =
        static_cast<std::int64_t>(static_cast<std::int32_t>(xmu)) *
        static_cast<std::int32_t>(ymu);
    bool mv = false, mn = false;
    rfw(rf[rm], ssfr_round32(xmu, ymu, prod, mv, mn));
    const std::uint64_t sum_w = static_cast<std::uint64_t>(xau) + yau;
    const std::uint32_t sum_v = static_cast<std::uint32_t>(sum_w);
    const std::uint32_t yau_inv = ~yau;
    const std::uint64_t dif_w = static_cast<std::uint64_t>(xau) + yau_inv + 1u;
    const std::uint32_t dif_v = static_cast<std::uint32_t>(dif_w);
    rfw(rf[ra], sum_v);
    rfw(rf[rs], dif_v);
    if constexpr ((FlagMask & (kFlagAlu | kFlagMult)) != 0) {
        std::uint32_t& st = PeY ? c.astaty : c.astat;
        constexpr std::uint32_t clr =
            ((FlagMask & kFlagMult) ? ((1u << 6) | (1u << 7)) : 0u) |
            ((FlagMask & kFlagAlu) ? 0x0Fu : 0u);
        st &= ~clr;
        if constexpr ((FlagMask & kFlagMult) != 0) {
            if (mn) st |= 1u << 6;
            if (mv) st |= 1u << 7;
        }
        if constexpr ((FlagMask & kFlagAlu) != 0) {
            const bool az = (sum_v == 0 || dif_v == 0);
            const bool av = ((((xau ^ sum_v) & (yau ^ sum_v)) >> 31) != 0) ||
                            ((((xau ^ dif_v) & (yau_inv ^ dif_v)) >> 31) != 0);
            const bool an = ((sum_v | dif_v) & 0x80000000u) != 0;
            const bool ac = ((sum_w >> 32) != 0) || ((dif_w >> 32) != 0);
            if (az) st |= 0x01u;
            if (av) st |= 0x02u;
            if (an) st |= 0x04u;
            if (ac) st |= 0x08u;
        }
    }
}

template <bool PeY, unsigned Cop, unsigned FlagMask = kFlagAll, class Core>
X32_JIT_INLINE bool compute_mf(Core& c, unsigned rm, unsigned ra,
                       unsigned xm, unsigned ym, unsigned xa, unsigned ya) {
    auto* const rf = PeY ? c.s : c.r;
    SharcCore::MrAcc& mf = PeY ? c.msf : c.mrf;
    std::uint32_t& st = PeY ? c.astaty : c.astat;
    if constexpr (Cop >= 0x18) {
        float fxm = 0, fym = 0, fxa = 0, fya = 0;
        const std::uint32_t xmu = rfu(rf[xm]);
        const std::uint32_t ymu = rfu(rf[ym]);
        const std::uint32_t xau = rfu(rf[xa]);
        const std::uint32_t yau = rfu(rf[ya]);
        std::memcpy(&fxm, &xmu, 4);
        std::memcpy(&fym, &ymu, 4);
        std::memcpy(&fxa, &xau, 4);
        std::memcpy(&fya, &yau, 4);
        const float prod = fxm * fym;
        float fa = 0;
        bool fix_ovf = false;
        std::uint32_t fix_uv = 0;
        if constexpr (Cop == 0x18) fa = fxa + fya;
        else if constexpr (Cop == 0x19) fa = fxa - fya;
        else if constexpr (Cop == 0x1A) {
            fa = fast_ldexpf(static_cast<float>(static_cast<std::int32_t>(xau)),
                             static_cast<std::int32_t>(yau));
        }
        else if constexpr (Cop == 0x1C) fa = (fxa + fya) * 0.5f;
        else if constexpr (Cop == 0x1D) fa = fxa < 0 ? -fxa : fxa;
        else if constexpr (Cop == 0x1E) fa = fxa > fya ? fxa : fya;
        else if constexpr (Cop == 0x1F) fa = fxa < fya ? fxa : fya;
        else if constexpr (Cop == 0x1B) {
            const double q = std::nearbyint(
                fast_ldexp(static_cast<double>(fxa), static_cast<std::int32_t>(yau)));
            fix_ovf = q > 2147483647.0 || q < -2147483648.0;
            const double cl = q > 2147483647.0 ? 2147483647.0
                            : q < -2147483648.0 ? -2147483648.0 : q;
            const std::int32_t iv = static_cast<std::int32_t>(cl);
            fix_uv = static_cast<std::uint32_t>(iv);
            std::memcpy(&fa, &iv, 4);
        } else {
            return false;
        }
        std::uint32_t pu = 0, au = 0;
        std::memcpy(&pu, &prod, 4);
        std::memcpy(&au, &fa, 4);
        rfw(rf[rm], pu);
        rfw(rf[ra], au);
        if constexpr ((FlagMask & (kFlagAlu | kFlagMult)) != 0) {
            constexpr std::uint32_t clr =
                ((FlagMask & kFlagMult) ? ((1u << 6) | (1u << 7)) : 0u) |
                ((FlagMask & kFlagAlu) ? 0x0Fu : 0u);
            st &= ~clr;
            if constexpr ((FlagMask & kFlagMult) != 0) {
                if (f32_is_neg_nonzero(pu)) st |= 1u << 6;
                if (f32_is_inf(pu)) st |= 1u << 7;
            }
            if constexpr ((FlagMask & kFlagAlu) != 0) {
                if constexpr (Cop == 0x1B) {
                    if (fix_uv == 0) st |= 0x01u;
                    if (fix_ovf) st |= 0x02u;
                    if (fix_uv & 0x80000000u) st |= 0x04u;
                } else {
                    if (f32_is_zero(au)) st |= 0x01u;
                    if (f32_is_inf(au)) st |= 0x02u;
                    if (f32_is_neg_nonzero(au)) st |= 0x04u;
                }
            }
        }
        return true;
    } else {
        constexpr unsigned alu_sel = Cop & 3;
        constexpr unsigned mul_kind = Cop >> 2;
        const std::uint32_t xmu = rfu(rf[xm]);
        const std::uint32_t ymu = rfu(rf[ym]);
        const std::uint32_t xau = rfu(rf[xa]);
        const std::uint32_t yau = rfu(rf[ya]);
        const std::int64_t prod =
            static_cast<std::int64_t>(static_cast<std::int32_t>(xmu)) *
            static_cast<std::int32_t>(ymu);
        const std::int64_t pp =
            static_cast<std::int64_t>(static_cast<std::uint64_t>(prod) << 1);
        bool mn = false, mv = false;
        if constexpr (mul_kind == 0x01) {
            rfw(rf[rm], ssfr_round32(xmu, ymu, prod, mv, mn));
        } else if constexpr (mul_kind == 0x02) {
            mr_add(mf, pp);
            mn = (mf.hi < 0);
            mv = (mf.hi != static_cast<std::int16_t>((mf.lo >> 63) ? -1 : 0));
        } else if constexpr (mul_kind == 0x03) {
            SharcCore::MrAcc t = mf;
            mr_add(t, pp);
            rfw(rf[rm], static_cast<std::uint32_t>(t.lo >> 32));
            mn = (t.hi < 0);
            mv = (t.hi != static_cast<std::int16_t>((t.lo >> 63) ? -1 : 0));
        } else if constexpr (mul_kind == 0x04) {
            mr_sub(mf, pp);
            mn = (mf.hi < 0);
            mv = (mf.hi != static_cast<std::int16_t>((mf.lo >> 63) ? -1 : 0));
        } else if constexpr (mul_kind == 0x05) {
            SharcCore::MrAcc t = mf;
            mr_sub(t, pp);
            rfw(rf[rm], static_cast<std::uint32_t>(t.lo >> 32));
            mn = (t.hi < 0);
            mv = (t.hi != static_cast<std::int16_t>((t.lo >> 63) ? -1 : 0));
        } else {
            return false;
        }
        bool az = false, av = false, an = false, ac = false;
        if constexpr (alu_sel == 0) {
            const std::uint64_t w = static_cast<std::uint64_t>(xau) + yau;
            const std::uint32_t v = static_cast<std::uint32_t>(w);
            rfw(rf[ra], v);
            az = (v == 0);
            av = (((xau ^ v) & (yau ^ v)) >> 31) != 0;
            an = (v & 0x80000000u) != 0;
            ac = (w >> 32) != 0;
        } else if constexpr (alu_sel == 1) {
            const std::uint32_t ny = ~yau;
            const std::uint64_t w = static_cast<std::uint64_t>(xau) + ny + 1u;
            const std::uint32_t v = static_cast<std::uint32_t>(w);
            rfw(rf[ra], v);
            az = (v == 0);
            av = (((xau ^ v) & (ny ^ v)) >> 31) != 0;
            an = (v & 0x80000000u) != 0;
            ac = (w >> 32) != 0;
        } else if constexpr (alu_sel == 2) {
            const std::uint64_t w = static_cast<std::uint64_t>(xau) + yau;
            const std::uint32_t v = static_cast<std::uint32_t>(w >> 1);
            rfw(rf[ra], v);
            az = (v == 0);
            an = (v & 0x80000000u) != 0;
            ac = (w >> 32) != 0;
        }
        if constexpr ((FlagMask & (kFlagAlu | kFlagMult)) != 0) {
            constexpr std::uint32_t clr =
                ((FlagMask & kFlagMult) ? ((1u << 6) | (1u << 7)) : 0u) |
                ((FlagMask & kFlagAlu) ? 0x0Fu : 0u);
            st &= ~clr;
            if constexpr ((FlagMask & kFlagMult) != 0) {
                if (mn) st |= 1u << 6;
                if (mv) st |= 1u << 7;
            }
            if constexpr ((FlagMask & kFlagAlu) != 0) {
                if (az) st |= 0x01u;
                if (av) st |= 0x02u;
                if (an) st |= 0x04u;
                if (ac) st |= 0x08u;
            }
        }
        return true;
    }
}

template <bool PeY, unsigned Op, bool Flags = true, class Core>
X32_JIT_INLINE bool compute_mult(Core& c, unsigned rn, unsigned rx, unsigned ry) {
    auto* const rf = PeY ? c.s : c.r;
    std::uint32_t& st = PeY ? c.astaty : c.astat;
    SharcCore::MrAcc& mf = PeY ? c.msf : c.mrf;
    SharcCore::MrAcc& mb = PeY ? c.msb : c.mrb;
    const std::uint32_t x32 = rfu(rf[rx]);
    const std::uint32_t y32 = rfu(rf[ry]);

    if constexpr (Op == 0x30) {
        float fx = 0.0f, fy = 0.0f;
        std::memcpy(&fx, &x32, 4);
        std::memcpy(&fy, &y32, 4);
        const float p = fx * fy;
        std::uint32_t u;
        std::memcpy(&u, &p, 4);
        rfw(rf[rn], u);
        if constexpr (Flags) {
            st &= ~((1u << 6) | (1u << 7));
            if (f32_is_neg_nonzero(u)) st |= 1u << 6;
            if (f32_is_inf(u)) st |= 1u << 7;
        }
        return true;
    } else if constexpr ((Op & 0xC0) == 0) {
        if constexpr (Op == 0x14) { mf = {}; return true; }
        else if constexpr (Op == 0x16) { mb = {}; return true; }
        else if constexpr ((Op & 0x0C) == 0x00) {
            constexpr bool use_b = (Op & 2) != 0;
            const SharcCore::MrAcc& src = use_b ? mb : mf;
            if constexpr (Op == 0x00 || Op == 0x02) {
                rfw(rf[rn], static_cast<std::uint32_t>(src.lo >> 32));
            } else {
                rfw(rf[rn], mr_sat_mr1(src));
            }
            return true;
        } else if constexpr ((Op & 0xF8) == 0x18) {
            constexpr bool use_b = (Op & 2) != 0;
            SharcCore::MrAcc& tgt = use_b ? mb : mf;
            const SharcCore::MrAcc rounded = mr_rounded(tgt);
            if constexpr ((Op & 0x04) != 0) {
                tgt.lo = rounded.lo & 0xFFFFFFFF00000000ull;
                tgt.hi = rounded.hi;
            } else {
                rfw(rf[rn], static_cast<std::uint32_t>(rounded.lo >> 32));
            }
            return true;
        } else {
            return false;
        }
    } else {
        std::uint32_t res_out = 0;
        bool wrote_rn = false;
        exec_fixed_mult(Op, x32, y32, mf, mb, st, Flags, res_out, wrote_rn);
        if (wrote_rn) rfw(rf[rn], res_out);
        return true;
    }
}

template <bool PeY, unsigned Cu, unsigned Op, bool Flags = true, class Core>
X32_JIT_INLINE bool compute_shifter(Core& c, unsigned rn, unsigned rx, unsigned ry) {
    auto* const rf = PeY ? c.s : c.r;
    std::uint32_t& st = PeY ? c.astaty : c.astat;
    const std::uint32_t x32 = rfu(rf[rx]);
    const std::int32_t sh = static_cast<std::int32_t>(rfu(rf[ry]));

    if constexpr ((Op == 0x00 && Cu == 2) || Op == 0x20 ||
                  ((Op == 0x04 || Op == 0x24 || Op == 0x08) && Cu == 2)) {
        rfw(rf[rn], exec_basic_shift(Op, x32, sh, rfu(rf[rn]),
                                  st, Flags));
        return true;
    } else if constexpr (Op == 0xC0 || Op == 0xC4 || Op == 0xC8) {
        const unsigned bit = static_cast<unsigned>(sh) & 31;
        std::uint32_t v = x32;
        if constexpr (Op == 0xC0) v |= (1u << bit);
        else if constexpr (Op == 0xC4) v &= ~(1u << bit);
        else v ^= (1u << bit);
        rfw(rf[rn], v);
        return true;
    } else if constexpr (Op == 0xCC) {
        const unsigned bit = static_cast<unsigned>(sh) & 31;
        st &= ~((1u << 12) | (1u << 13));
        if (!(x32 & (1u << bit))) st |= 1u << 12;
        return true;
    } else if constexpr ((Op == 0x80 || Op == 0x84) && !(Op == 0x84 && Cu == 2)) {
        const std::int32_t v = static_cast<std::int32_t>(x32);
        int exp;
        if (v == 0) exp = -152;
        else {
            int a = v < 0 ? ~v : v;
            exp = 0;
            while ((a & 0x40000000) == 0) { a <<= 1; ++exp; }
        }
        rfw(rf[rn], static_cast<std::uint32_t>(exp + 1) << 24);
        return true;
    } else if constexpr (Op == 0x88) {
        rfw(rf[rn], x32 == 0 ? 32u : static_cast<unsigned>(__builtin_clz(x32)));
        return true;
    } else if constexpr (Op == 0x8C) {
        int z = 31;
        if (x32 != 0xFFFFFFFFu) {
            for (int i = 31; i >= 0; --i) {
                if (x32 & (1u << i)) { z = 30 - i; break; }
            }
        }
        rfw(rf[rn], static_cast<std::uint32_t>(z));
        return true;
    } else if constexpr ((Op == 0x40 && Cu != 0) || Op == 0x48 || Op == 0x44 ||
                         Op == 0x4C || Op == 0x64 || Op == 0x6C) {
        const std::uint32_t y32 = static_cast<std::uint32_t>(sh);
        const unsigned pos = y32 & 0x3Fu;
        const unsigned len = (y32 >> 6) & 0x3Fu;
        std::uint32_t dummy = 0;
        rfw(rf[rn], exec_fext_fdep(Op, x32, pos, len, rfu(rf[rn]),
                                Flags ? st : dummy));
        return true;
    } else {
        return false;
    }
}

template <bool PeY, unsigned Op, bool Flags = true, class Core>
X32_JIT_INLINE bool compute_alu(Core& c, std::uint64_t inst,
                        unsigned rn, unsigned rx, unsigned ry) {
    auto* const rf = PeY ? c.s : c.r;
    std::uint32_t& st = PeY ? c.astaty : c.astat;

    auto alu_flags = [&](std::uint32_t v, bool ac = false, bool av = false) __attribute__((always_inline)) {
        if constexpr (Flags) {
            st &= ~0x0Fu;
            if (v == 0) st |= 0x01;
            if (av) st |= 0x02;
            if (v & 0x80000000u) st |= 0x04;
            if (ac) st |= 0x08;
        } else {
            (void)v; (void)ac; (void)av;
        }
    };
    auto add_flags = [&](std::uint32_t x, std::uint32_t y, std::uint32_t cin) __attribute__((always_inline)) {
        const std::uint64_t w = static_cast<std::uint64_t>(x) + y + cin;
        const std::uint32_t v = static_cast<std::uint32_t>(w);
        if constexpr (Flags) {
            alu_flags(v, (w >> 32) != 0, (((x ^ v) & (y ^ v)) >> 31) != 0);
        }
        return v;
    };
    auto set_f = [&](float v) __attribute__((always_inline)) {
        std::uint32_t u;
        std::memcpy(&u, &v, 4);
        rfw(rf[rn], u);
        if constexpr (Flags) {
            st &= ~0x0Fu;
            if (f32_is_zero(u)) st |= 0x01;
            if (f32_is_inf(u)) st |= 0x02;
            if (f32_is_neg_nonzero(u)) st |= 0x04;
        }
    };

    if constexpr ((Op & 0xF0) == 0x70 || (Op & 0xF0) == 0xF0) {
        const unsigned rs = static_cast<unsigned>((inst >> 12) & 0xF);
        const unsigned ra = static_cast<unsigned>((inst >> 8) & 0xF);
        const unsigned dx = static_cast<unsigned>((inst >> 4) & 0xF);
        const unsigned dy = static_cast<unsigned>(inst & 0xF);
        const std::uint32_t dxu = rfu(rf[dx]);
        const std::uint32_t dyu = rfu(rf[dy]);
        if constexpr ((Op & 0xF0) == 0xF0) {
            float fdx = 0, fdy = 0;
            std::memcpy(&fdx, &dxu, 4);
            std::memcpy(&fdy, &dyu, 4);
            std::uint32_t su = 0, au = 0;
            const float sum = fdx + fdy, dif = fdx - fdy;
            std::memcpy(&su, &sum, 4);
            std::memcpy(&au, &dif, 4);
            rfw(rf[ra], su);
            rfw(rf[rs], au);
            if constexpr (Flags) {
                st &= ~0x0Fu;
                if (f32_is_zero(su) || f32_is_zero(au)) st |= 0x01u;
                if (f32_is_inf(su) || f32_is_inf(au)) st |= 0x02u;
                if (f32_is_neg_nonzero(su) || f32_is_neg_nonzero(au)) st |= 0x04u;
            }
        } else {
            const std::uint64_t sum_w = static_cast<std::uint64_t>(dxu) + dyu;
            const std::uint32_t sum_v = static_cast<std::uint32_t>(sum_w);
            const std::uint32_t ny = ~dyu;
            const std::uint64_t dif_w = static_cast<std::uint64_t>(dxu) + ny + 1u;
            const std::uint32_t dif_v = static_cast<std::uint32_t>(dif_w);
            rfw(rf[ra], sum_v);
            rfw(rf[rs], dif_v);
            if constexpr (Flags) {
                const bool az = (sum_v == 0 || dif_v == 0);
                const bool av =
                    ((((dxu ^ sum_v) & (dyu ^ sum_v)) >> 31) != 0) ||
                    ((((dxu ^ dif_v) & (ny ^ dif_v)) >> 31) != 0);
                const bool an = ((sum_v | dif_v) & 0x80000000u) != 0;
                const bool ac = ((sum_w >> 32) != 0) || ((dif_w >> 32) != 0);
                st &= ~0x0Fu;
                if (az) st |= 0x01u;
                if (av) st |= 0x02u;
                if (an) st |= 0x04u;
                if (ac) st |= 0x08u;
            }
        }
        return true;
    } else if constexpr (Op == 0x00) {
        return true;
    } else {
        const std::uint32_t x32 = rfu(rf[rx]);
        const std::uint32_t y32 = rfu(rf[ry]);
        if constexpr (Op == 0x0A || Op == 0x0B) {
            const bool eq = x32 == y32;
            const bool lt = (Op == 0x0A)
                ? static_cast<std::int32_t>(x32) < static_cast<std::int32_t>(y32)
                : x32 < y32;
            st &= ~0x0Fu;
            if (eq) st |= 0x01;
            if (lt) st |= 0x04;
            st = (st & 0x00FFFFFFu) | ((st >> 1) & 0x7F000000u) |
                 ((!eq && !lt) ? 0x80000000u : 0u);
            return true;
        } else if constexpr (Op == 0x01) {
            rf[rn] = add_flags(x32, y32, 0); return true;
        } else if constexpr (Op == 0x02) {
            rf[rn] = add_flags(x32, ~y32, 1); return true;
        } else if constexpr (Op == 0x05) {
            rf[rn] = add_flags(x32, y32, (st & 0x08) ? 1u : 0u); return true;
        } else if constexpr (Op == 0x06) {
            rf[rn] = add_flags(x32, ~y32, (st & 0x08) ? 1u : 0u); return true;
        } else if constexpr (Op == 0x09) {
            const std::uint64_t w = static_cast<std::uint64_t>(x32) + y32;
            const std::uint32_t v = static_cast<std::uint32_t>(w >> 1);
            rf[rn] = v; alu_flags(v, (w >> 32) != 0); return true;
        } else if constexpr (Op == 0x21) {
            rf[rn] = x32; alu_flags(x32); return true;
        } else if constexpr (Op == 0x22) {
            rf[rn] = add_flags(~x32, 0, 1); return true;
        } else if constexpr (Op == 0x25) {
            rf[rn] = add_flags(x32, 0, (st & 0x08) ? 1u : 0u); return true;
        } else if constexpr (Op == 0x26) {
            rf[rn] = add_flags(x32, 0xFFFFFFFFu, (st & 0x08) ? 1u : 0u); return true;
        } else if constexpr (Op == 0x29) {
            rf[rn] = add_flags(x32, 1, 0); return true;
        } else if constexpr (Op == 0x2A) {
            rf[rn] = add_flags(x32, 0xFFFFFFFFu, 0); return true;
        } else if constexpr (Op == 0x30) {
            const std::int32_t v = static_cast<std::int32_t>(x32);
            const std::uint32_t a = v < 0 ? 0u - x32 : x32;
            rf[rn] = a; alu_flags(a, false, x32 == 0x80000000u); return true;
        } else if constexpr (Op == 0x40) {
            const std::uint32_t v = x32 & y32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr (Op == 0x41) {
            const std::uint32_t v = x32 | y32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr (Op == 0x42) {
            const std::uint32_t v = x32 ^ y32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr (Op == 0x43) {
            const std::uint32_t v = ~x32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr (Op == 0x61) {
            const std::uint32_t v =
                static_cast<std::int32_t>(x32) < static_cast<std::int32_t>(y32) ? x32 : y32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr (Op == 0x62) {
            const std::uint32_t v =
                static_cast<std::int32_t>(x32) > static_cast<std::int32_t>(y32) ? x32 : y32;
            rf[rn] = v; alu_flags(v); return true;
        } else if constexpr ((Op & 0x80) == 0) {
            return compute_shifter<PeY, 0, Op, Flags>(c, rn, rx, ry);
        } else {
            float fx = 0.0f, fy = 0.0f;
            std::memcpy(&fx, &x32, 4);
            std::memcpy(&fy, &y32, 4);
            if constexpr (Op == 0x81) { set_f(fx + fy); return true; }
            else if constexpr (Op == 0x82) { set_f(fx - fy); return true; }
            else if constexpr (Op == 0x89) { set_f((fx + fy) * 0.5f); return true; }
            else if constexpr (Op == 0x91) { const float s0 = fx + fy; set_f(s0 < 0 ? -s0 : s0); return true; }
            else if constexpr (Op == 0x92) { const float d0 = fx - fy; set_f(d0 < 0 ? -d0 : d0); return true; }
            else if constexpr (Op == 0xA1) { set_f(fx); return true; }
            else if constexpr (Op == 0xA2) { set_f(-fx); return true; }
            else if constexpr (Op == 0xB0) { set_f(fx < 0 ? -fx : fx); return true; }
            else if constexpr (Op == 0xE1) { set_f(fx < fy ? fx : fy); return true; }
            else if constexpr (Op == 0xE2) { set_f(fx > fy ? fx : fy); return true; }
            else if constexpr (Op == 0xC9) {
                const double d = static_cast<double>(fx);
                const double q = (c.mode1 & (1u << 15)) ? std::trunc(d) : std::nearbyint(d);
                const bool ovf = q > 2147483647.0 || q < -2147483648.0;
                const double cl = q > 2147483647.0 ? 2147483647.0
                                : q < -2147483648.0 ? -2147483648.0 : q;
                const std::uint32_t v = static_cast<std::uint32_t>(static_cast<std::int32_t>(cl));
                rf[rn] = v; alu_flags(v, false, ovf); return true;
            } else if constexpr (Op == 0xCA) {
                set_f(static_cast<float>(static_cast<std::int32_t>(x32))); return true;
            } else if constexpr (Op == 0xDA) {
                set_f(fast_ldexpf(static_cast<float>(static_cast<std::int32_t>(x32)),
                                  static_cast<std::int32_t>(y32)));
                return true;
            } else if constexpr (Op == 0xD9 || Op == 0xDD) {
                const double v = fast_ldexp(static_cast<double>(fx),
                                            static_cast<std::int32_t>(y32));
                const double q = (Op == 0xD9) ? std::nearbyint(v) : std::trunc(v);
                const bool ovf = q > 2147483647.0 || q < -2147483648.0;
                const double cl = q > 2147483647.0 ? 2147483647.0
                                : q < -2147483648.0 ? -2147483648.0 : q;
                const std::uint32_t res = static_cast<std::uint32_t>(static_cast<std::int32_t>(cl));
                rf[rn] = res; alu_flags(res, false, ovf);
                return true;
            } else if constexpr (Op == 0xCD) {
                const double q = std::trunc(static_cast<double>(fx));
                const bool ovf = q > 2147483647.0 || q < -2147483648.0;
                const double cl = q > 2147483647.0 ? 2147483647.0
                                : q < -2147483648.0 ? -2147483648.0 : q;
                const std::uint32_t res = static_cast<std::uint32_t>(static_cast<std::int32_t>(cl));
                rf[rn] = res; alu_flags(res, false, ovf);
                return true;
            } else if constexpr (Op == 0xA5) {
                set_f(fx); return true;
            } else if constexpr (Op == 0xBD) {
                set_f(fast_ldexpf(fx, static_cast<std::int32_t>(y32))); return true;
            } else if constexpr (Op == 0xAD) {
                rf[rn] = ((x32 & 0x7FFFFFu) << 8) | 0x80000000u; return true;
            } else if constexpr (Op == 0xC1) {
                bool ovf = false;
                const std::uint32_t v = exec_logb(fx, ovf);
                rf[rn] = v;
                alu_flags(v, false, ovf);
                return true;
            } else if constexpr (Op == 0xC4) {
                set_f(fx != 0.0f ? 1.0f / fx : 3.4e38f); return true;
            } else if constexpr (Op == 0xC5) {
                set_f(fx > 0.0f ? 1.0f / std::sqrt(fx) : 3.4e38f); return true;
            } else if constexpr (Op == 0xE0) {
                set_f(std::copysign(fx, fy)); return true;
            } else if constexpr (Op == 0xE3) {
                const float lim = fy < 0 ? -fy : fy;
                set_f(fx > lim ? lim : fx < -lim ? -lim : fx); return true;
            } else if constexpr (Op == 0x8A) {
                if constexpr (Flags) {
                    st &= ~0x0Fu;
                    if (fx == fy) st |= 0x01;
                    if (fx < fy) st |= 0x04;
                    st = (st & 0x00FFFFFFu) | ((st >> 1) & 0x7F000000u) |
                         ((fx > fy) ? 0x80000000u : 0u);
                }
                return true;
            } else {
                return compute_shifter<PeY, 0, Op, Flags>(c, rn, rx, ry);
            }
        }
    }
}

template <bool PeY, unsigned O, bool Flags = true, class Core>
X32_JIT_INLINE bool compute_imm_shift(Core& c, unsigned data12,
                              unsigned rn, unsigned rx) {
    auto* const rf = PeY ? c.s : c.r;
    std::uint32_t& st = PeY ? c.astaty : c.astat;
    const std::int32_t sh = static_cast<std::int8_t>(data12 & 0xFF);
    const std::uint32_t x32 = rfu(rf[rx]);

    if constexpr (O == 0x00 || O == 0x04 || O == 0x08 || O == 0x20 || O == 0x24) {
        rfw(rf[rn], exec_basic_shift(O, x32, sh, rfu(rf[rn]),
                                  st, Flags));
        return true;
    } else if constexpr (O == 0xC0 || O == 0xC4 || O == 0xC8) {
        const unsigned bit = data12 & 31;
        std::uint32_t v = x32;
        if constexpr (O == 0xC0) v |= 1u << bit;
        else if constexpr (O == 0xC4) v &= ~(1u << bit);
        else v ^= 1u << bit;
        rfw(rf[rn], v);
        return true;
    } else if constexpr (O == 0xCC) {
        const unsigned bit = data12 & 31;
        st &= ~((1u << 12) | (1u << 13));
        if (!(x32 & (1u << bit))) st |= 1u << 12;
        return true;
    } else if constexpr (O == 0x40 || O == 0x48 || O == 0x44 || O == 0x4C ||
                         O == 0x64 || O == 0x6C) {
        const unsigned pos = data12 & 0x3F;
        const unsigned len = (data12 >> 6) & 0x3F;
        std::uint32_t dummy = 0;
        rfw(rf[rn], exec_fext_fdep(O, x32, pos, len, rfu(rf[rn]),
                                Flags ? st : dummy));
        return true;
    } else {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Direct ureg fast getters / setters for JIT

template <unsigned Ureg>
X32_INLINE std::uint64_t get_ureg_c(const SharcCore& c) {
    constexpr unsigned group = (Ureg >> 4) & 0xF;
    constexpr unsigned idx = Ureg & 0xF;
    if constexpr (group == 0) return c.r[idx];
    else if constexpr (group == 1) return c.ireg[idx];
    else if constexpr (group == 2) return c.mreg[idx];
    else if constexpr (group == 3) return c.lreg[idx];
    else if constexpr (group == 4) return c.breg[idx];
    else if constexpr (group == 5) return c.s[idx];
    else if constexpr (group == 7 && idx == 0) return c.ustat[0];
    else if constexpr (group == 7 && idx == 1) return c.ustat[1];
    else if constexpr (group == 7 && idx == 2) return c.mode1;
    else if constexpr (group == 7 && idx == 3) return c.mmask;
    else if constexpr (group == 7 && idx == 4) return c.mode2;
    else if constexpr (group == 7 && idx == 5) return c.flags;
    else if constexpr (group == 7 && idx == 6) return c.astat;
    else if constexpr (group == 7 && idx == 7) return c.astaty;
    else if constexpr (group == 7 && idx == 8) return c.stky;
    else if constexpr (group == 7 && idx == 9) return c.stkyy;
    else if constexpr (group == 7 && idx == 0xE) return c.ustat[2];
    else if constexpr (group == 7 && idx == 0xF) return c.ustat[3];
    else return slow_get_ureg(c, Ureg);
}

template <unsigned Ureg>
X32_INLINE void set_ureg_c(SharcCore& c, std::uint64_t value) {
    constexpr unsigned group = (Ureg >> 4) & 0xF;
    constexpr unsigned idx = Ureg & 0xF;
    if constexpr (group == 0) c.r[idx] = value;
    else if constexpr (group == 1) c.ireg[idx] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 2) c.mreg[idx] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 3) c.lreg[idx] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 4) {
        c.breg[idx] = static_cast<std::uint32_t>(value);
        c.ireg[idx] = static_cast<std::uint32_t>(value);
    } else if constexpr (group == 5) c.s[idx] = value;
    else if constexpr (group == 7 && idx == 0) c.ustat[0] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 1) c.ustat[1] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 4) c.mode2 = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 5) c.flags = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 6) c.astat = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 7) c.astaty = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 0xE) c.ustat[2] = static_cast<std::uint32_t>(value);
    else if constexpr (group == 7 && idx == 0xF) c.ustat[3] = static_cast<std::uint32_t>(value);
    else slow_set_ureg(c, Ureg, value);
}

template <unsigned Ureg, class T>
X32_INLINE std::uint32_t get_ureg_q(const SharcCore& c, const JitRegs<T>& q) {
    constexpr unsigned group = (Ureg >> 4) & 0xF;
    constexpr unsigned idx = Ureg & 0xF;
    if constexpr (group == 0) return rfu(q.r[idx]);
    else if constexpr (group == 1) return q.ireg[idx];
    else if constexpr (group == 2) return q.mreg[idx];
    else if constexpr (group == 3) return q.lreg[idx];
    else if constexpr (group == 4) return q.breg[idx];
    else if constexpr (group == 5) return rfu(q.s[idx]);
    else if constexpr (Ureg == 0x76) return q.astat;
    else if constexpr (Ureg == 0x77) return q.astaty;
    else return static_cast<std::uint32_t>(get_ureg_c<Ureg>(c));
}

template <unsigned Ureg, class T>
X32_INLINE void set_ureg_q(SharcCore& c, JitRegs<T>& q, std::uint64_t value) {
    constexpr unsigned group = (Ureg >> 4) & 0xF;
    constexpr unsigned idx = Ureg & 0xF;
    const std::uint32_t v = static_cast<std::uint32_t>(value);
    if constexpr (group == 0) rfw(q.r[idx], v);
    else if constexpr (group == 1) q.ireg[idx] = v;
    else if constexpr (group == 2) q.mreg[idx] = v;
    else if constexpr (group == 3) { q.lreg[idx] = v; q.window(idx); }
    else if constexpr (group == 4) { q.breg[idx] = v; q.ireg[idx] = v; q.window(idx); }
    else if constexpr (group == 5) rfw(q.s[idx], v);
    else if constexpr (Ureg == 0x76) q.astat = v;
    else if constexpr (Ureg == 0x77) q.astaty = v;
    else set_ureg_c<Ureg>(c, value);
}

} // namespace x32::dsp::inl
