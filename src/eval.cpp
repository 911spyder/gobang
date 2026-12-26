#include "eval.h"

#include <algorithm>

namespace {
constexpr EvalWeights FREESTYLE =
#include "weights_freestyle.inc"
    ;
constexpr EvalWeights STANDARD =
#include "weights_standard.inc"
    ;
}  // namespace

const EvalWeights& evalWeights(Rule rule) { return rule == Rule::Freestyle ? FREESTYLE : STANDARD; }

int evaluate(const Board& b) {
    const EvalWeights& w = evalWeights(b.rule());
    Color us = b.sideToMove(), them = ~us;
    int score = w.bias + b.evalToMove(us) + b.evalWaiting(them);
    for (int i = 0; i < PRESENCE_COUNT; ++i) {
        if (b.count(us, PRESENCE[i])) score += w.presence[0][i];
        if (b.count(them, PRESENCE[i])) score += w.presence[1][i];
    }
    return std::clamp(score, -EVAL_LIMIT, EVAL_LIMIT);
}
