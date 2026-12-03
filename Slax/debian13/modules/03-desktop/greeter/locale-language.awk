# Read LANG without executing the system locale configuration as shell code.
/^[[:space:]]*LANG[[:space:]]*=/ {
   sub(/^[^=]*=[[:space:]]*/, "")
   sub(/[[:space:]]+#.*$/, "")
   sub(/[[:space:]]+$/, "")
   if (/^"[^"]*"$/ || /^'[^']*'$/) $0=substr($0, 2, length($0)-2)
   language=$0
}
END {
   if (language ~ /^[a-zA-Z0-9_@.-]+$/) print language
}
