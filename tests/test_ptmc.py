"""Run the tests of the PTM compiler, components/ptm/ptmc."""

import unittest
from pathlib import Path


def load_tests(loader, _tests, _pattern):
    suites = unittest.TestLoader().discover(str(Path(__file__).parent / "ptmc"), "test_ptmc_*.py")
    return loader.suiteClass([suites])


if __name__ == "__main__":
    unittest.main()
