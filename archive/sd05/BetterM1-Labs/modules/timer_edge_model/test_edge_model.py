import unittest

from edge_model import (
    EDGE, FAULT_READ, LAST_ACCEPTED, PERIOD, PROBES, START,
    Limits, Model, Result, Timer, legacy_check, replay, signature,
)


class PackageETests(unittest.TestCase):
    def test_replay_reproduces_report_fields_for_all_compatible_models(self):
        expected = Result("SAMPLE", START, LAST_ACCEPTED, 12_000_000, 3_487_711, 1_117_854)
        for model in (Model.M1, Model.M2, Model.M3):
            with self.subTest(model=model):
                self.assertEqual(replay(model), expected)

    def test_strict_modulus_keeps_final_sample_and_is_not_a_trace_match(self):
        self.assertEqual(replay(Model.M0), Result("INPUT_END", START, 0, 0, 3_487_714, FAULT_READ))


class IdentificationTests(unittest.TestCase):
    def test_single_edge_sample_cannot_distinguish_three_models(self):
        for m in (Model.M1, Model.M2, Model.M3):
            self.assertEqual(signature(m, PROBES["legacy anchors"]), (START, LAST_ACCEPTED, PERIOD))
        self.assertEqual(signature(Model.M0, PROBES["legacy anchors"]), (START, LAST_ACCEPTED, 0))

    def test_missed_transient_aliases_strict_modulus(self):
        schedule = PROBES["miss edge"]
        self.assertEqual(signature(Model.M0, schedule), (PERIOD - 1, 1, 3))
        self.assertEqual(signature(Model.M3, schedule), signature(Model.M0, schedule))

    def test_ideal_double_read_separates_all_four(self):
        schedule = PROBES["edge double-read"]
        expected = ((0, 0, 3), (PERIOD, PERIOD, 2), (PERIOD, PERIOD, PERIOD), (PERIOD, 0, 3))
        self.assertEqual(tuple(signature(m, schedule) for m in Model), expected)
        # One tick late, the two strict-modulus read sequences alias again.
        self.assertEqual(signature(Model.M0, schedule, bias=1), signature(Model.M3, schedule, bias=1))

    def test_adjacent_exact_ticks_separate_all_without_ack(self):
        expected = ((0, 1), (PERIOD, 0), (PERIOD, PERIOD), (PERIOD, 1))
        self.assertEqual(tuple(signature(m, PROBES["edge then next tick"]) for m in Model), expected)

    def test_held_value_releases_only_on_ack(self):
        counter = Timer(Model.M2)
        counter.ack(EDGE - 1)
        self.assertEqual(counter.read(EDGE), PERIOD)
        self.assertEqual(counter.read(EDGE + PERIOD), PERIOD)
        counter.ack(EDGE + PERIOD)
        self.assertEqual(counter.read(EDGE + PERIOD), 0)
        self.assertEqual(counter.read(EDGE + PERIOD + 1), 1)
        self.assertEqual(signature(Model.M2, PROBES["delayed ACK"]), (PERIOD, PERIOD, 0, 1))

    def test_underlying_transient_modulus_repeats_on_later_edges(self):
        counter = Timer(Model.M3)
        self.assertEqual(counter.read(EDGE + 1), 1)
        self.assertEqual(counter.read(EDGE + PERIOD), PERIOD)
        self.assertEqual(counter.read(EDGE + PERIOD), 0)

    def test_closed_form_steps_match_independent_single_tick_reference(self):
        for model in Model:
            for n in range(2, 10):
                for start in range(n):
                    for gap in range(3 * n + 2):
                        count, transient = start, False
                        for _ in range(gap):
                            count += 1
                            transient = model is Model.M3 and count == n
                            if model is Model.M2:
                                count = min(count, n)
                            elif count == n + (model is Model.M1):
                                count = 0
                        timer = Timer(model, start, n)
                        self.assertEqual(timer.read(gap), n if transient else count)
                        self.assertEqual(timer.read(gap), count)


class BudgetTests(unittest.TestCase):
    def test_initial_and_polled_range_failures(self):
        self.assertEqual(legacy_check(PERIOD, []).status, "START")
        self.assertEqual(legacy_check(1, [2, PERIOD]), Result("SAMPLE", 1, 2, PERIOD, 1, 2))

    def test_exact_limits_and_priority(self):
        self.assertEqual(legacy_check(0, [3], Limits(3, 3, 1, 1)).status, "TARGET")
        self.assertEqual(legacy_check(0, [4], Limits(3, 3, 1, 1)).status, "BUDGET")
        self.assertEqual(legacy_check(0, [0], Limits(3, 3, 1, 1)).status, "STALLED")
        self.assertEqual(legacy_check(0, [1, 3], Limits(3, 3, 1, 1)),
                         Result("POLL_LIMIT", 0, 1, 1, 1, 1))
        self.assertEqual(legacy_check(0, [PERIOD // 2 + 1], Limits(3, 3)).ticks, 0)

    def test_stale_cutoff_and_recovery(self):
        self.assertEqual(legacy_check(7, [7] * 256).polls, 256)
        self.assertEqual(legacy_check(7, [7] * 255 + [8] + [8] * 256).polls, 512)

    def test_10_second_synthetic_success_and_step_limit(self):
        step = 120_000
        samples = ((START + poll * step) % PERIOD for poll in range(1, 1001))
        self.assertEqual(legacy_check(START, samples), Result("TARGET", START, START, START, 120_000_000, 1000))
        self.assertEqual(legacy_check(START, [START + step + 1]), Result("BUDGET", START, START, START + step + 1, 0, 1))

    def test_entire_unobserved_cycle_aliases_stall(self):
        counter = Timer(Model.M0)
        elapsed = counter.read(PERIOD)
        self.assertEqual(legacy_check(START, [elapsed], Limits(1, 1, 1, 1)).status, "STALLED")

    def test_probe_budgets_and_monotonic_time(self):
        schedule = PROBES["edge double-read"]
        self.assertEqual(len(signature(Model.M3, schedule, read_budget=3, tick_budget=EDGE + 3)), 3)
        with self.assertRaisesRegex(ValueError, "read budget"):
            signature(Model.M3, schedule, read_budget=2)
        with self.assertRaisesRegex(ValueError, "tick budget"):
            signature(Model.M3, schedule, tick_budget=EDGE + 2)
        with self.assertRaisesRegex(ValueError, "backwards"):
            signature(Model.M3, reversed(schedule))


if __name__ == "__main__":
    unittest.main()
