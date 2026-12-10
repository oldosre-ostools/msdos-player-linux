/* The Neko Project 21/W core relies on the min()/max() macros that MSVC's
   <windows.h> defines; MinGW's and the POSIX layer's do not, and libstdc++
   #undefs them anyway. Functions survive that. Force-included into the
   files that need them when building with GCC or Clang. */
#ifndef NP21_MINMAX_H
#define NP21_MINMAX_H
#ifdef __cplusplus
template <class A, class B> static inline auto min(A a, B b) -> decltype(a < b ? a : b) { return a < b ? a : b; }
template <class A, class B> static inline auto max(A a, B b) -> decltype(a > b ? a : b) { return a > b ? a : b; }
#endif
#endif
