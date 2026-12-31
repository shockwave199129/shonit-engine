#!/bin/bash
# Prints what CHANGELOG.md says about a version, and fails when it says nothing.
awk -v want="## $1" '
    $0 == want || index($0, want " ") == 1 { on = 1; next }
    /^## / { on = 0 }
    on { print; if ($0 ~ /[^ ]/) found = 1 }
    END { exit !found }
' CHANGELOG.md
