# 63F09-monitor

- `src/` : the monitor, in the internal ROM of the SoC.
- `srm/` : the SRM console, in the NOR, started by the monitor (`make -C srm run` : on SIMH, screen of 1280 x 720).
- `tests/` : the tests (`make test`) ; `tests/testcon/` : a small console for those of the monitor.
