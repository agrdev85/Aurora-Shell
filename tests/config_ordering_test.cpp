#include "config/ordering.h"
#include "tests/test_check.h"

#include <string>
#include <vector>

namespace {

  void checkPreferredOrder() {
    const std::vector<std::string> items{"a", "b", "c", "d"};
    const auto ordered = aurora::config::applyPreferredOrder(
        items, std::vector<std::string>{"c", "a", "unknown"},
        [](const std::string& item) { return item; }
    );
    TEST_CHECK(ordered.size() == 4);
    TEST_CHECK(ordered[0] == "c");
    TEST_CHECK(ordered[1] == "a");
    TEST_CHECK(ordered[2] == "b");
    TEST_CHECK(ordered[3] == "d");
  }

  void checkNoPreferred() {
    const std::vector<int> items{1, 2, 3};
    const auto ordered = aurora::config::applyPreferredOrder(
        items, std::vector<std::string>{}, [](int item) { return std::to_string(item); }
    );
    TEST_CHECK(ordered == items);
  }

  void checkDuplicates() {
    const std::vector<std::string> items{"x", "y", "z"};
    const auto ordered = aurora::config::applyPreferredOrder(
        items, std::vector<std::string>{"y", "y", "z"},
        [](const std::string& item) { return item; }
    );
    TEST_CHECK(ordered.size() == 3);
    TEST_CHECK(ordered[0] == "y");
    TEST_CHECK(ordered[1] == "z");
    TEST_CHECK(ordered[2] == "x");
  }

} // namespace

int main() {
  checkPreferredOrder();
  checkNoPreferred();
  checkDuplicates();
  return 0;
}
