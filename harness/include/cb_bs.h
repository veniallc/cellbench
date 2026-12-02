#ifndef CB_BS_H
#define CB_BS_H
/* One Black-Scholes formula. PPE passes double and erf; the SPU kernel passes float and erff. */
#define CB_BS_PRICE(S, K, T, R, SIG, Cp, Pp, SQRT, LOG, EXP, ERF, HALF, ONE, ZERO) do { \
  typeof(S) _s = (S), _k = (K), _t = (T), _r = (R), _v = (SIG); \
  typeof(S) _sqrtT, _d1, _d2, _df, _nd1, _nd2, _nmd1, _nmd2; \
  if (_t <= (ZERO) || _v <= (ZERO) || _s <= (ZERO) || _k <= (ZERO)) { \
    *(Cp) = (ZERO); \
    *(Pp) = (ZERO); \
  } else { \
    _sqrtT = SQRT(_t); \
    _d1 = (LOG(_s / _k) + (_r + (HALF) * _v * _v) * _t) / (_v * _sqrtT); \
    _d2 = _d1 - _v * _sqrtT; \
    _df = EXP(-(_r) * _t); \
    _nd1 = (HALF) * ((ONE) + ERF(_d1 * (typeof(_d1))0.7071067811865476)); \
    _nd2 = (HALF) * ((ONE) + ERF(_d2 * (typeof(_d1))0.7071067811865476)); \
    _nmd1 = (HALF) * ((ONE) + ERF((-_d1) * (typeof(_d1))0.7071067811865476)); \
    _nmd2 = (HALF) * ((ONE) + ERF((-_d2) * (typeof(_d1))0.7071067811865476)); \
    *(Cp) = _s * _nd1 - _k * _df * _nd2; \
    *(Pp) = _k * _df * _nmd2 - _s * _nmd1; \
  } \
} while (0)
#endif
