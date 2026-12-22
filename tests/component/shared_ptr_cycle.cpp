#include <memory>
#include "scenario.h"

struct Node {
    std::shared_ptr<Node> next;
};

static std::shared_ptr<Node> make_node() { return std::make_shared<Node>(); }

int main() {
    {
        const std::shared_ptr<Node> first = make_node();
        const std::shared_ptr<Node> second = make_node();
        first->next = second;
        second->next = first;
    }
    mlt_report();
    return mlt::test::finish();
}
