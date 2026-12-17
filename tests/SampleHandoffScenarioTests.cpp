// The scenarios of HandoffScenarios.h for the product's hand-over. Its take-up
// is one atomic exchange, so writers cannot publish in the middle of it: the
// sets of a contended take-up are published right before it.
#include "HandoffScenarios.h"
#include "engine/SampleHandoff.h"

TEST_CASE ("Hand-over scenarios: first take-up, other slots, Clear and restore before a block, Clear during a block", "[sample-handoff]")
{
    using H = fxtend::SampleHandoff;

    handoffscenario::checkAll<H> ([] (H& handoff, const std::vector<handoffscenario::Spec>& during) -> fxtend::SampleSources
    {
        for (const auto& spec : during)
            handoff.publish (handoffscenario::setOf<H> (spec));

        return handoff.acquire();
    }, 8);
}
