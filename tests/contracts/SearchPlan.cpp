#include "../../shared/search/QueryPlan.h"
#include <cassert>
#include <iostream>

int main() {
    using namespace sketch::search;
    auto plan = parseQuery("about a month ago I had a heavy riff in F# on guitar");
    assert(plan.keyHint == "f#");
    assert(plan.instrumentHint == "guitar");
    assert(plan.acousticHint == "heavy");
    assert(plan.fromUTC == "relative:month");
    assert(plan.usedGrammarFallback);
    assert(!plan.usedModel);

    auto emoji = parseQuery("🔥");
    assert(emoji.lexicalQuery.find("🔥") != std::string::npos);

    sketch::domain::AssetSummary asset;
    asset.title = "F# aggressive riff";
    asset.tagTexts = {"🔥", "heavy"};
    auto score = rankHit(plan, asset, {"user tagged heavy", "filename"});
    assert(score > 0);

    std::cout << "search_plan ok\n";
    return 0;
}
