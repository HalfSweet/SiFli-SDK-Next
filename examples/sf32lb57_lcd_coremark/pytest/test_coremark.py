"""Exercise the real BL2 to HCPU handoff through the Lab Agent's UART."""


def test_xip(dut):
    dut.expect(r"\| BL2 \| ptab v3", timeout=5)
    dut.expect(r"SF32LB57-LCD FLASH \| XIP 0x12020000")
    dut.expect(r"HCPU clock \(Hz\)\s+: 240000000")
    for mode, seed in (("performance", "0xe9f5"), ("validation", "0x18f2")):
        dut.expect(f"2K {mode} run parameters", timeout=22)
        ticks = dut.expect(r"Total ticks\s+: \d+\r?\n", timeout=22)
        assert 10 * 240_000_000 <= int(ticks.split(":")[1]) < 2**32
        dut.expect(r"Iterations\s+: 10000")
        dut.expect(r"Compiler flags\s+: -Ofast .* -mfloat-abi=hard")
        dut.expect(rf"seedcrc\s+: {seed}")
        dut.expect(r"Correct operation validated\.")
    score = dut.expect(r"CoreMark/MHz\s+: [0-9.]+\r?\n")
    assert float(score.split(":")[1]) > 0
    dut.expect("SF32LB57-LCD PASS")
