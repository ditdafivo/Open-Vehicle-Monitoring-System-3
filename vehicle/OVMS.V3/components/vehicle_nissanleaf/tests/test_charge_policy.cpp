// Run with: g++ -std=c++11 -Wall -Wextra -Werror test_charge_policy.cpp -o /tmp/leaf-charge-test && /tmp/leaf-charge-test
#include "../src/nl_charge_policy.h"
#include <cassert>
#include <cstdlib>

using Action = LeafChargePolicy::Action;
using Period = LeafChargePolicy::Period;
using Override = LeafChargePolicy::Override;

constexpr int64_t Second = 1000000;

static time_t LocalTime(int month, int day, int hour, int minute, int second)
  {
  struct tm local = {};
  local.tm_year = 126;
  local.tm_mon = month - 1;
  local.tm_mday = day;
  local.tm_hour = hour;
  local.tm_min = minute;
  local.tm_sec = second;
  local.tm_isdst = -1;
  return mktime(&local);
  }

static void TestSchedule()
  {
  setenv("TZ", "MST7MDT,M3.2.0,M11.1.0", 1);
  tzset();
  LeafChargePolicy::Schedule schedule;
  assert(schedule.SetDaily("14:02", "14:05"));
  assert(LeafChargePolicy::LocalPeriod(0, schedule) == Period::Unknown);
  auto saturday = [&](int minute, int second) {
    return LeafChargePolicy::LocalPeriod(LocalTime(12, 26, 14, minute, second), schedule);
  };
  LeafChargePolicy policy;
  policy.Observe(0, true, true, false);
  assert(policy.Evaluate(0, true, saturday(1, 59), true) == Action::None);
  assert(policy.Evaluate(Second, true, saturday(2, 0), true) == Action::Stop);
  policy.StopRequested();
  policy.Observe(2 * Second, true, false, false);
  assert(saturday(4, 59) == Period::Peak);
  assert(policy.Evaluate(181 * Second, true, saturday(5, 0), true) == Action::Wake);
  policy.Observe(182 * Second, true, false, false);
  assert(policy.Evaluate(182 * Second, true, saturday(5, 1), true) == Action::Start);

  assert(schedule.SetDaily("23:58", "00:03"));
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 26, 23, 58, 0), schedule) == Period::Peak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 27, 0, 0, 0), schedule) == Period::Peak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 27, 0, 3, 0), schedule) == Period::OffPeak);
  for (auto invalid : {"", "1:00", "24:00", "12:60", "17-00", "ab:cd", "21:00"})
    {
    assert(!schedule.SetDaily(invalid, "21:00"));
    assert(!schedule.daily && schedule.start == 17 * 60 && schedule.end == 21 * 60);
    }
  assert(LeafChargePolicy::LocalPeriod(0) == Period::Unknown);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 21, 16, 59, 59)) == Period::OffPeak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 21, 17, 0, 0)) == Period::Peak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 25, 20, 59, 59)) == Period::Peak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 25, 21, 0, 0)) == Period::OffPeak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 26, 17, 0, 0)) == Period::OffPeak);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(12, 27, 17, 0, 0)) == Period::OffPeak);
  assert(LocalTime(12, 21, 17, 0, 0) % 86400 == 0);
  assert(LocalTime(6, 22, 17, 0, 0) % 86400 == 23 * 3600);
  assert(LeafChargePolicy::LocalPeriod(LocalTime(6, 22, 17, 0, 0)) == Period::Peak);
  }

static void TestPeakStopAndResume()
  {
  LeafChargePolicy policy;
  assert(!policy.Observe(0, LeafChargePolicy::PlugConnected(0x98), true, false));
  assert(policy.Evaluate(0, false, Period::Peak, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::Unknown, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::OffPeak, true) == Action::None);
  assert(policy.Evaluate(Second, true, Period::Peak, true) == Action::Stop);
  policy.StopRequested();
  assert(policy.Evaluate(Second + 1, true, Period::Peak, true) == Action::None);
  assert(!policy.Observe(2 * Second, LeafChargePolicy::PlugConnected(0x88), false, false));
  assert(policy.BlocksLimitStart(true, Period::Peak));
  assert(policy.Evaluate(60 * Second, true, Period::Unknown, true) == Action::None);
  assert(policy.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::Wake);
  assert(policy.Evaluate(60 * Second + 1, true, Period::OffPeak, true) == Action::None);
  assert(!policy.Observe(60 * Second + 2, true, false, false));
  assert(policy.Evaluate(60 * Second + 2, true, Period::OffPeak, true) == Action::Start);
  policy.Observe(61 * Second, true, true, false);
  assert(!policy.HasHold());
  assert(!policy.BlocksLimitStart(true, Period::OffPeak));
  }

static void TestCanceledResume()
  {
  LeafChargePolicy paused;
  paused.Observe(0, true, true, false);
  assert(paused.Evaluate(0, true, Period::Peak, true) == Action::Stop);
  paused.StopRequested();
  paused.Observe(Second, true, false, false);

  LeafChargePolicy unplugged = paused;
  assert(unplugged.Observe(2 * Second, LeafChargePolicy::PlugConnected(0x80), false, false));
  assert(unplugged.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::None);
  LeafChargePolicy stopped = paused;
  stopped.ManualStop();
  assert(stopped.ManuallyStopped());
  assert(!stopped.HasHold());
  assert(stopped.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::None);
  stopped.Observe(61 * Second, false, false, false);
  assert(!stopped.ManuallyStopped());
  LeafChargePolicy full = paused;
  assert(full.Observe(2 * Second, true, false, true));
  assert(full.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::None);
  assert(paused.Evaluate(2 * Second, true, Period::OffPeak, false) == Action::None);
  assert(!paused.HasHold());

  LeafChargePolicy waiting_for_timer;
  waiting_for_timer.Observe(0, true, false, false);
  assert(waiting_for_timer.Evaluate(0, true, Period::Peak, true) == Action::None);
  assert(waiting_for_timer.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::None);
  }

static void TestManualOverride()
  {
  LeafChargePolicy policy;
  policy.Observe(0, true, true, false);
  assert(policy.Evaluate(0, true, Period::Peak, true) == Action::Stop);
  policy.StopRequested();
  policy.ManualStart(Second);
  assert(policy.OverrideSource() == Override::AppStart);
  assert(!policy.HasHold());
  assert(!policy.BlocksLimitStart(true, Period::Peak));
  assert(policy.Evaluate(Second, true, Period::Peak, false) == Action::None);
  policy.Observe(8 * Second, false, false, false);
  policy.Observe(9 * Second, true, true, false);
  assert(!policy.Overridden());
  assert(policy.Evaluate(9 * Second, true, Period::Peak, true) == Action::Stop);

  LeafChargePolicy asleep;
  asleep.ManualStart(0);
  asleep.Observe(Second, true, false, false);
  assert(asleep.OverrideSource() == Override::AppStart);
  asleep.ManualStop();
  assert(asleep.OverrideSource() == Override::None);
  assert(asleep.ManuallyStopped());
  asleep.ManualStart(2 * Second);
  assert(!asleep.ManuallyStopped());

  LeafChargePolicy unplugged;
  unplugged.Observe(0, false, false, false);
  unplugged.ManualStart(Second);
  unplugged.Observe(2 * Second, true, true, false);
  assert(!unplugged.Overridden());
  }

static void TestDeferredStart()
  {
  LeafChargePolicy policy;
  policy.Observe(0, true, false, false);
  assert(policy.Evaluate(0, true, Period::Peak, true, true) == Action::None);
  assert(policy.HasDeferredStart());
  assert(policy.HasHold());
  assert(!policy.PausedCharging());
  assert(policy.BlocksLimitStart(true, Period::OffPeak));
  assert(policy.Evaluate(Second, true, Period::Unknown, true) == Action::None);
  assert(policy.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::Wake);
  assert(policy.Evaluate(61 * Second, true, Period::OffPeak, true) == Action::None);
  policy.Observe(62 * Second, true, false, false);
  assert(policy.Evaluate(62 * Second, true, Period::OffPeak, true) == Action::Start);
  for (int second = 72; second <= 82; second += 10)
    {
    policy.Observe(second * Second, true, false, false);
    assert(policy.Evaluate(second * Second, true, Period::OffPeak, true) == Action::Start);
    }
  policy.Observe(92 * Second, true, false, false);
  assert(policy.Evaluate(92 * Second, true, Period::OffPeak, true) == Action::None);
  policy.Observe(93 * Second, true, true, false);
  assert(!policy.HasHold());
  assert(!policy.BlocksLimitStart(true, Period::OffPeak));
  }

static void TestDeferredStartGatesAndCancellation()
  {
  LeafChargePolicy policy;
  policy.Observe(0, true, false, false);
  assert(policy.Evaluate(0, false, Period::Peak, true, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::OffPeak, true, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::Unknown, true, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::Peak, false, true) == Action::None);
  assert(policy.Evaluate(0, true, Period::Peak, true) == Action::None);
  assert(!policy.HasHold());
  assert(policy.Evaluate(0, true, Period::Peak, true, true) == Action::None);
  assert(policy.HasDeferredStart());

  LeafChargePolicy unplugged = policy;
  assert(unplugged.Observe(Second, false, false, false));
  assert(!unplugged.HasHold());
  assert(unplugged.Evaluate(Second, true, Period::OffPeak, true) == Action::None);

  LeafChargePolicy canceled = policy;
  canceled.ClearSchedule(); // Option or automatic charge control turned off.
  assert(!canceled.HasHold());
  assert(canceled.Evaluate(Second, true, Period::OffPeak, true) == Action::None);

  LeafChargePolicy target_met = policy;
  assert(target_met.Evaluate(Second, true, Period::Peak, false, true) == Action::None);
  assert(!target_met.HasHold());

  LeafChargePolicy stopped = policy;
  stopped.ManualStop();
  assert(!stopped.HasHold());
  assert(stopped.Evaluate(Second, true, Period::Peak, true, true) == Action::None);
  assert(!stopped.HasHold());
  assert(stopped.Evaluate(Second, true, Period::OffPeak, true) == Action::None);

  LeafChargePolicy overridden = policy;
  overridden.ManualStart(Second);
  assert(!overridden.HasHold());
  assert(overridden.Evaluate(Second, true, Period::Peak, true, true) == Action::None);
  assert(overridden.Overridden());
  assert(!overridden.HasHold());

  LeafChargePolicy charging = policy;
  charging.Observe(Second, true, true, false);
  assert(!charging.HasHold());
  assert(charging.Evaluate(Second, true, Period::Peak, true) == Action::Stop);
  charging.StopRequested();
  assert(charging.PausedCharging());
  assert(!charging.HasDeferredStart());

  assert(policy.Evaluate(Second, true, Period::OffPeak, false) == Action::None);
  assert(!policy.HasHold());
  }

static void TestDoublePump()
  {
  LeafChargePolicy policy;
  policy.Observe(0, true, true, false);
  policy.StopRequested();
  policy.Observe(Second, true, false, false);
  assert(!policy.Overridden()); // An open charging relay is not an unplug.
  assert(policy.Observe(2 * Second, false, false, false));
  assert(policy.Observe(5 * Second, true, false, false));
  assert(policy.OverrideSource() == Override::DoublePlug);
  assert(policy.Evaluate(5 * Second, true, Period::Peak, false) == Action::None);
  assert(policy.Evaluate(6 * Second, true, Period::Peak, false) == Action::Start);

  LeafChargePolicy late;
  late.Observe(0, true, false, false);
  late.Observe(4 * Second, false, false, false);
  late.Observe(5 * Second + 1, true, true, false);
  assert(!late.Overridden());
  assert(late.Evaluate(5 * Second + 1, true, Period::Peak, true) == Action::Stop);

  LeafChargePolicy off_peak;
  off_peak.Observe(0, true, false, false);
  off_peak.Observe(Second, false, false, false);
  off_peak.Observe(2 * Second, true, false, false);
  assert(off_peak.Overridden());
  assert(off_peak.Evaluate(3 * Second, false, Period::OffPeak, false) == Action::Start);
  }

static void TestWakeRetries()
  {
  LeafChargePolicy policy;
  policy.Observe(0, true, true, false);
  policy.StopRequested();
  policy.Observe(Second, true, false, false);
  assert(policy.Evaluate(60 * Second, true, Period::OffPeak, true) == Action::Wake);
  assert(policy.Evaluate(69 * Second, true, Period::OffPeak, true) == Action::None);
  assert(policy.Evaluate(70 * Second, true, Period::OffPeak, true) == Action::Wake);
  assert(policy.Evaluate(80 * Second, true, Period::OffPeak, true) == Action::Wake);
  assert(policy.Evaluate(90 * Second, true, Period::OffPeak, true) == Action::None);
  policy.Observe(91 * Second, false, false, false);
  assert(policy.Evaluate(91 * Second, true, Period::OffPeak, true) == Action::None);
  }

int main()
  {
  TestSchedule();
  TestPeakStopAndResume();
  TestCanceledResume();
  TestManualOverride();
  TestDeferredStart();
  TestDeferredStartGatesAndCancellation();
  TestDoublePump();
  TestWakeRetries();
  }
