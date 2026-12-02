# CellBench Public Feedback — T15 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c:15:26: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   15 | static inline void load4(vec_float *s0, vec_float *s1, vec_float *s2,
      |                          ^~~~~~~~~
      |                          vec_float4
kernel.c:15:41: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   15 | static inline void load4(vec_float *s0, vec_float *s1, vec_float *s2,
      |                                         ^~~~~~~~~
      |                                         vec_float4
kernel.c:15:56: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   15 | static inline void load4(vec_float *s0, vec_float *s1, vec_float *s2,
      |                                                        ^~~~~~~~~
      |                                                        vec_float4
kernel.c:16:26: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   16 |                          vec_float *s3, const unsigned char *p)
      |                          ^~~~~~~~~
      |                          vec_float4
kernel.c:41:46: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   41 | static inline void calc4(unsigned char *out, vec_float S, vec_float K, vec_float T,
      |                                              ^~~~~~~~~
      |                                              vec_float4
kernel.c:41:59: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   41 | static inline void calc4(unsigned char *out, vec_float S, vec_float K, vec_float T,
      |                                                           ^~~~~~~~~
      |                                                           vec_float4
kernel.c:41:72: error: unknown type name 'vec_float'; did you mean 'vec_float4'?
   41 | static inline void calc4(unsigned char *out, vec_float S, vec_float K, vec_float T,
      |                                                                        ^~~~~~~~~
      |                                                                        vec_float4
kernel.c:91:21: error: unknown type name 'cb_ctrl_t'
   91 | int cb_kernel(const cb_ctrl_t *c)
      |                     ^~~~~~~~~
kernel.c: In function 'cb_kernel':
kernel.c:93:31: error: request for member 'n' in something not a structure or union
   93 |   uint64_t n = 0, m = 0, k = c->n;
      |                               ^~
kernel.c:96:14: error: request for member 'fparam' in something not a structure or union
   96 |   float r = c->fparam[0];
      |              ^~
kernel.c:97:18: error: request for member 'fparam' in something not a structure or union
   97 |   float sigma = c->fparam[1];
      |                  ^~
kernel.c:99:3: warning: implicit declaration of function 'cb_slice' [-Wimplicit-function-declaration]
   99 |   cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
      |   ^~~~~~~~
kernel.c:99:13: error: request for member 'n' in something not a structure or union
   99 |   cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
      |             ^~
kernel.c:99:19: error: request for member 'spe_index' in something not a structure or union
   99 |   cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
      |                   ^~
kernel.c:99:33: error: request for member 'spe_count' in something not a structure or union
   99 |   cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
      |                                 ^~
kernel.c:104:13: error: request for member 'ea_in' in something not a structure or union
  104 |   eas[0] = c->ea_in[0] + (unsigned long long)begin * 4u;
      |             ^~
kernel.c:105:13: error: request for member 'ea_in' in something not a structure or union
  105 |   eas[1] = c->ea_in[1] + (unsigned long long)begin * 4u;
      |             ^~
kernel.c:106:13: error: request for member 'ea_in' in something not a structure or union
  106 |   eas[2] = c->ea_in[2] + (unsigned long long)begin * 4u;
      |             ^~
kernel.c:107:13: erro
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
