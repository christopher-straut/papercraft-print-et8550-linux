# What tests/window/run.sh leaves out of the comparison: the numbers of a line that window-check starts
# with "~". Those depend on the computer: sizes in pixels, and how far a step got in a given time.
/^   ~ /s/[0-9][0-9]*/#/g
# The version of the app in the About window, so that a new version leaves the expected texts as they are.
# app-checks compare the version the app prints with the version it was built as.
/^   about: /s/| Version [0-9][0-9.]* /| Version # /
