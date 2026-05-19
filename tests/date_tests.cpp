#include "sqllite/date.hpp"

#include <cassert>
#include <string>

namespace {

void acceptsDateOnlyLiteral()
{
  auto result = sqllite::parseDateLiteral("2026-05-19");
  assert(result.isOk());
  assert(result.value().text == "2026-05-19 00:00:00");
}

void acceptsDateTimeLiteral()
{
  auto result = sqllite::parseDateLiteral("2026-05-19 15:43:00");
  assert(result.isOk());
  assert(result.value().text == "2026-05-19 15:43:00");
}

void rejectsInvalidDateLiteral()
{
  auto result = sqllite::parseDateLiteral("2026/05/19");
  assert(!result.isOk());
}

} // namespace

void runDateTests()
{
  acceptsDateOnlyLiteral();
  acceptsDateTimeLiteral();
  rejectsInvalidDateLiteral();
}
