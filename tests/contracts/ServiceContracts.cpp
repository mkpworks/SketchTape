#include "../../shared/services/InMemoryServices.h"
#include "../../shared/services/FeatureEntitlements.h"
#include <cassert>
#include <iostream>

using namespace sketch;
using namespace sketch::domain;
using namespace sketch::services;

static void testInMemoryRoundTrip() {
    auto bundle = makeInMemoryBundle();
    ProjectId project;
    project.value = "proj-1";
    auto reg = bundle.library->registerAudio("/tmp/demo/Take One", "import", project);
    assert(reg.ok());
    auto got = bundle.library->get(reg.value);
    assert(got.ok());
    assert(got.value.projectId.value == "proj-1");

    auto rev = bundle.annotations->updateTitle(reg.value, "F# aggressive riff", 1);
    assert(rev.ok());
    assert(rev.value == 2);

    auto conflict = bundle.annotations->updateTitle(reg.value, "stale", 1);
    assert(!conflict.ok());
    assert(conflict.error == ServiceError::Conflict);

    auto tags = bundle.annotations->setTagTexts(reg.value, {"🔥", "heavy"}, 2);
    assert(tags.ok());

    SearchRequest q;
    q.text = "aggressive";
    q.limit = 10;
    auto page = bundle.search->query(q);
    assert(page.ok());
    assert(page.value.hits.size() == 1);
    assert(!page.value.hits[0].evidence.empty());

    auto emoji = bundle.search->query([&] {
        SearchRequest r;
        r.text = "🔥";
        return r;
    }());
    assert(emoji.ok());
    assert(emoji.value.hits.size() == 1);

    auto changes = bundle.library->changesSince(0);
    assert(changes.ok());
    assert(changes.value.size() >= 3);
    assert(bundle.library->currentSequence() == changes.value.back().sequence);

    assert(bundle.sync->status().ok());
    assert(bundle.analyzers->available("music-understanding") == false);
}

static void testEntitlementAdapter() {
    FeatureEntitlements e;
    // Development builds enable all; recording must be reported.
    assert(e.hasFeature("recording"));
    assert(!e.editionName().empty());
}

int main() {
    testInMemoryRoundTrip();
    testEntitlementAdapter();
    std::cout << "service_contracts ok\n";
    return 0;
}
