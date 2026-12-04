// The judge builds from source for each submission. A single strategy unit
// shares the standard headers and lets short vector operations inline.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O1")
#endif
#include "Vec.cc"
#include "ZcyPathPlanner.cc"
#include "ZcyPattern.cc"
#include "ZcyReaction.cc"
#include "ZcyDodge.cc"
#include "ZcyBot.cc"
