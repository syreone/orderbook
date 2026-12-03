#include "orderbook/build_info.hpp"

#include <gtest/gtest.h>

namespace {

TEST(BuildInfo, NamesASupportedCompiler) {
  const auto name = orderbook::compiler();
  EXPECT_TRUE(name.starts_with("gcc ") || name.starts_with("clang ")) << name;
}

}  // namespace
