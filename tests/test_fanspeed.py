# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeff Curless
# See the LICENSE file in the project root for the full license text.

"""Tests for fanspeed.GetCaseFanSpeed with a mocked RPi.GPIO and a controlled clock."""
# pylint: disable=redefined-outer-name,missing-function-docstring,unused-argument,protected-access
# (pytest fixtures are injected as same-named arguments; test names are their docs)
import os
import subprocess
import sys
from unittest import mock

import pytest

import fanspeed
from fanspeed import GetCaseFanSpeed


class Clock:
    '''Stand-in for time.time() that only moves when told to.'''
    def __init__(self) -> None:
        self.now = 1000.0

    def __call__(self) -> float:
        return self.now

    def advance(self, seconds: float) -> None:
        '''Move the clock forward.'''
        self.now += seconds


@pytest.fixture
def gpio(monkeypatch):
    '''A fresh mock GPIO module for each test.'''
    fake = mock.MagicMock(name="GPIO")
    monkeypatch.setattr(fanspeed, "GPIO", fake)
    return fake


@pytest.fixture
def clock(monkeypatch):
    '''Replace fanspeed's time.time() with a controllable clock.'''
    fake = Clock()
    monkeypatch.setattr(fanspeed.time, "time", fake)
    return fake


def pulse(fan: GetCaseFanSpeed, clock: Clock, after: float) -> None:
    '''Simulate a tachometer falling edge *after* seconds from now.'''
    clock.advance(after)
    fan._calcRPM(18)


def test_gpio_setup(gpio, clock):
    fan = GetCaseFanSpeed(18)
    gpio.setmode.assert_called_once_with(gpio.BCM)
    gpio.setup.assert_called_once_with(18, gpio.IN, pull_up_down=gpio.PUD_UP)
    gpio.add_event_detect.assert_called_once_with(18, gpio.FALLING, fan._calcRPM)


def test_rpm_zero_before_any_pulse(gpio, clock):
    assert GetCaseFanSpeed(18).RPM == 0.0


@pytest.mark.parametrize("interval, rpm", [
    (0.010, 3000.0),   # 100 Hz / 2 pulses per rev * 60
    (0.020, 1500.0),
    (0.100, 300.0),
])
def test_rpm_from_pulse_interval(gpio, clock, interval, rpm):
    fan = GetCaseFanSpeed(18)
    pulse(fan, clock, interval)
    pulse(fan, clock, interval)
    assert fan.RPM == pytest.approx(rpm)


def test_bounce_is_ignored(gpio, clock):
    fan = GetCaseFanSpeed(18)
    pulse(fan, clock, 0.010)
    assert fan.RPM == pytest.approx(3000.0)
    pulse(fan, clock, 0.003)              # < 5 ms: rejected
    assert fan.RPM == pytest.approx(3000.0)
    pulse(fan, clock, 0.007)              # measured from the last *accepted* pulse: 10 ms
    assert fan.RPM == pytest.approx(3000.0)


def test_rpm_drops_to_zero_when_fan_stops(gpio, clock):
    fan = GetCaseFanSpeed(18)
    pulse(fan, clock, 0.010)
    clock.advance(fanspeed.WAIT_TIME - 0.01)
    assert fan.RPM == pytest.approx(3000.0)   # still within the timeout
    clock.advance(0.02)
    assert fan.RPM == 0.0                     # no pulse for > WAIT_TIME


def test_close_is_idempotent_and_only_releases_its_pin(gpio, clock):
    fan = GetCaseFanSpeed(18)
    fan.close()
    fan.close()
    gpio.remove_event_detect.assert_called_once_with(18)
    gpio.cleanup.assert_called_once_with(18)


def test_context_manager_closes(gpio, clock):
    with GetCaseFanSpeed(23):
        gpio.cleanup.assert_not_called()
    gpio.cleanup.assert_called_once_with(23)


# ---------------------------------------------------------------------------
# load_gpio(): lazy import, and lgpio's notification pipe directory
# ---------------------------------------------------------------------------

@pytest.fixture
def fake_rpi(tmp_path, monkeypatch):
    '''
    A fake RPi.GPIO package on disk whose import acts like lgpio's: it fails
    unless it can create its pipe, in $LG_WD (after chdir'ing there) or the
    current directory.  Its import is real, unlike a sys.modules mock.
    '''
    pkg = tmp_path / "pkgs" / "RPi"
    pkg.mkdir(parents=True)
    (pkg / "__init__.py").write_text("", encoding="utf-8")
    (pkg / "GPIO.py").write_text(
        "import os\n"
        "if os.environ.get('LG_WD'):\n"
        "    os.chdir(os.environ['LG_WD'])\n"
        "open('.lgd-nfy0', 'w').close()\n", encoding="utf-8")
    monkeypatch.syspath_prepend(str(tmp_path / "pkgs"))
    for name in ("RPi", "RPi.GPIO"):
        monkeypatch.delitem(sys.modules, name, raising=False)
    monkeypatch.setattr(fanspeed, "GPIO", None)
    monkeypatch.delenv("LG_WD", raising=False)
    return tmp_path


def test_importing_fanspeed_does_not_load_gpio():
    # a fresh interpreter: sysmon without a case fan never imports lgpio
    code = "import sys, fanspeed; print('RPi.GPIO' in sys.modules)"
    out = subprocess.run([sys.executable, "-c", code], cwd=os.path.dirname(fanspeed.__file__),
                         capture_output=True, text=True, check=True).stdout
    assert out.strip() == "False"


def test_load_gpio_uses_runtime_dir_and_keeps_cwd(fake_rpi, monkeypatch):
    runtime = fake_rpi / "run"
    runtime.mkdir()
    start = fake_rpi / "readonly"
    start.mkdir()
    start.chmod(0o555)                   # like / when launched from the menu
    monkeypatch.setenv("XDG_RUNTIME_DIR", str(runtime))
    monkeypatch.chdir(start)
    try:
        module = fanspeed.load_gpio()
    finally:
        start.chmod(0o755)
    assert module is sys.modules["RPi.GPIO"] and fanspeed.GPIO is module
    assert os.environ["LG_WD"] == str(runtime)
    assert (runtime / ".lgd-nfy0").exists()
    assert os.getcwd() == str(start)     # lgpio's chdir is undone
    assert fanspeed.load_gpio() is module  # imported once


def test_load_gpio_without_runtime_dir_uses_cwd(fake_rpi, monkeypatch):
    monkeypatch.delenv("XDG_RUNTIME_DIR", raising=False)
    monkeypatch.chdir(fake_rpi)
    fanspeed.load_gpio()
    assert "LG_WD" not in os.environ
    assert (fake_rpi / ".lgd-nfy0").exists()


def test_load_gpio_keeps_existing_lg_wd(fake_rpi, monkeypatch):
    chosen = fake_rpi / "chosen"
    chosen.mkdir()
    monkeypatch.setenv("LG_WD", str(chosen))
    monkeypatch.setenv("XDG_RUNTIME_DIR", str(fake_rpi))
    monkeypatch.chdir(fake_rpi)
    fanspeed.load_gpio()
    assert (chosen / ".lgd-nfy0").exists()
    assert os.getcwd() == str(fake_rpi)


def test_import_failure_reaches_caller(fake_rpi, monkeypatch):
    # no writable pipe directory: the import fails inside GetCaseFanSpeed(),
    # where sysmon's _open_case_fan() catches and reports it
    monkeypatch.delenv("XDG_RUNTIME_DIR", raising=False)
    start = fake_rpi / "readonly"
    start.mkdir()
    start.chmod(0o555)
    monkeypatch.chdir(start)
    try:
        if os.access(start, os.W_OK):    # running as root: can't test this
            pytest.skip("directory permissions are not enforced for root")
        with pytest.raises(OSError):
            GetCaseFanSpeed(18)
    finally:
        start.chmod(0o755)
    assert fanspeed.GPIO is None
