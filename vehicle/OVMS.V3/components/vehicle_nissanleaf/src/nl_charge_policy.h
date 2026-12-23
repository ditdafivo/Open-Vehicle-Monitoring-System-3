#ifndef __NL_CHARGE_POLICY_H__
#define __NL_CHARGE_POLICY_H__

#include <stdint.h>
#include <time.h>

class LeafChargePolicy
  {
  public:
    enum class Period { Unknown, Peak, OffPeak };
    enum class Override { None, AppStart, DoublePlug };
    enum class Action { None, Stop, Wake, Start };

    static Period LocalPeriod(time_t now)
      {
      // The real-time clock starts at the Unix epoch until OVMS has a time source.
      struct tm local;
      if (now < 1577836800 || !localtime_r(&now, &local))
        return Period::Unknown;
      return local.tm_wday >= 1 && local.tm_wday <= 5 && local.tm_hour >= 17 && local.tm_hour < 21
        ? Period::Peak : Period::OffPeak;
      }

    static bool PlugConnected(uint8_t status)
      {
      // The AZE0 charger reports these values with the J1772 cable connected.
      return status == 0x88 || status == 0x98;
      }

    bool Observe(int64_t now, bool connected, bool charging, bool full)
      {
      bool cancel = false;
      if (connected && !m_connected)
        {
        const bool double_pump = m_first_insert >= 0 && now - m_first_insert <= OverrideWindow;
        m_first_insert = double_pump ? -1 : now;
        m_override = Override::None;
        if (double_pump)
          m_override = Override::DoublePlug;
        else if (m_manual_start_until && now <= m_manual_start_until)
          m_override = Override::AppStart;
        m_manual_start_until = 0;
        if (double_pump)
          {
          m_start_requested = true;
          m_next_attempt = now + Second;
          cancel = true;
          }
        }
      else if (!connected)
        {
        cancel = m_connected;
        ClearSchedule();
        m_override = Override::None;
        m_manual_stop = false;
        m_manual_start_until = 0;
        m_start_requested = false;
        }
      if (full)
        {
        cancel = cancel || HasHold() || m_start_requested;
        ClearSchedule();
        m_start_requested = false;
        }
      if (charging)
        {
        m_start_requested = false;
        if (m_deferred_start || m_start_attempts)
          ClearSchedule(); // Charging has resumed.
        }
      m_connected = connected;
      m_charging = charging;
      m_last_report = now;
      if (connected && m_wake_attempts && !m_start_attempts)
        m_next_attempt = now;
      return cancel;
      }

    void ManualStart(int64_t now)
      {
      ClearSchedule();
      m_manual_stop = false;
      m_start_requested = false;
      m_override = m_connected ? Override::AppStart : Override::None;
      // A sleeping charger can report the current connection after the app wakes it.
      m_manual_start_until = Fresh(now) ? 0 : now + OverrideWindow;
      }

    void ManualStop()
      {
      ClearSchedule();
      m_override = Override::None;
      m_first_insert = -1;
      m_manual_start_until = 0;
      m_start_requested = false;
      m_manual_stop = m_connected;
      }

    void ClearSchedule()
      {
      m_hold = false;
      m_deferred_start = false;
      m_next_stop = 0;
      m_next_attempt = 0;
      m_wake_attempts = 0;
      m_start_attempts = 0;
      }

    bool Overridden() const { return m_override != Override::None; }
    Override OverrideSource() const { return m_override; }
    bool ManuallyStopped() const { return m_manual_stop; }
    bool Connected() const { return m_connected; }
    bool HasHold() const { return m_hold || m_deferred_start; }
    bool PausedCharging() const { return m_hold; }
    bool HasDeferredStart() const { return m_deferred_start; }
    bool BlocksLimitStart(bool enabled, Period period) const
      {
      return m_manual_stop || (enabled && m_connected && !Overridden() && (period == Period::Peak || HasHold()));
      }

    void StopRequested()
      {
      m_deferred_start = false;
      m_hold = true;
      }

    Action Evaluate(int64_t now, bool enabled, Period period, bool limits_allow_start, bool defer_waiting = false)
      {
      if (!m_connected || m_manual_stop)
        return Action::None;
      if (enabled && !Overridden() && period == Period::Peak)
        {
        if (m_deferred_start && !limits_allow_start)
          ClearSchedule();
        if (defer_waiting && limits_allow_start && !m_charging && !HasHold())
          m_deferred_start = true;
        if (m_charging && Fresh(now) && now >= m_next_stop)
          {
          m_next_stop = now + 3 * Second;
          return Action::Stop;
          }
        return Action::None;
        }
      if (!m_start_requested && !(HasHold() && enabled && period == Period::OffPeak))
        return Action::None;
      if (!Overridden() && !limits_allow_start)
        {
        ClearSchedule();
        return Action::None;
        }
      if (now < m_next_attempt)
        return Action::None;
      if (!Fresh(now))
        {
        if (m_wake_attempts >= 3)
          return Action::None;
        ++m_wake_attempts;
        m_next_attempt = now + 10 * Second;
        return Action::Wake;
        }
      if (m_charging)
        {
        ClearSchedule();
        return Action::None;
        }
      if (m_start_attempts >= 3)
        return Action::None;
      ++m_start_attempts;
      m_next_attempt = now + 10 * Second;
      return Action::Start;
      }

  private:
    static constexpr int64_t Second = 1000000;
    static constexpr int64_t OverrideWindow = 5 * Second;

    bool Fresh(int64_t now) const { return m_last_report >= 0 && now - m_last_report <= 2 * Second; }

    bool m_connected = false;
    bool m_charging = false;
    Override m_override = Override::None;
    bool m_hold = false;
    bool m_deferred_start = false;
    bool m_manual_stop = false;
    bool m_start_requested = false;
    int64_t m_last_report = -1;
    int64_t m_first_insert = -1;
    int64_t m_manual_start_until = 0;
    int64_t m_next_stop = 0;
    int64_t m_next_attempt = 0;
    unsigned m_wake_attempts = 0;
    unsigned m_start_attempts = 0;
  };

#endif
