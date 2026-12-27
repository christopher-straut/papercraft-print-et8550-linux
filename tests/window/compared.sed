# What tests/window/run.sh leaves out of the comparison: the numbers of a line that window-check starts
# with "~". Those depend on the computer: sizes in pixels, and how far a step got in a given time.
/^   ~ /s/[0-9][0-9]*/#/g
