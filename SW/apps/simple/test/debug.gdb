# Let the block loop run uninterrupted. Pausing between transfers changes timing.
continue
vector-add-check
echo \nInspect the final block on HART 0 with these commands.\n
echo   zta print vadd::x[0]\n  zta print vadd::y[0]\n  zta print vadd::z[0]\n
echo Use 'zta vm 1' for HART 1 and 'zta log' for the full trace.\n
