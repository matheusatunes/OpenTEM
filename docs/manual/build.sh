#!/usr/bin/env bash
# Build the user manual (pdfLaTeX, three runs for the table of contents) and copy it to the Desktop.
set -euo pipefail
cd "$(dirname "$0")"
for i in 1 2 3; do pdflatex -interaction=nonstopmode -halt-on-error OpenTEM-Manual.tex >/dev/null || { tail -40 OpenTEM-Manual.log; exit 1; }; done
grep -E "^(LaTeX|Package) .*Warning|Missing character|Overfull" OpenTEM-Manual.log | sort | uniq -c | sort -rn | head -20 || true
rm -f OpenTEM-Manual.{aux,log,out,toc}
cp OpenTEM-Manual.pdf "$HOME/Desktop/OpenTEM-Manual.pdf"
echo "$(pwd)/OpenTEM-Manual.pdf → ~/Desktop ($(du -h OpenTEM-Manual.pdf | cut -f1), $(pdfinfo OpenTEM-Manual.pdf 2>/dev/null | awk '/Pages/{print $2}') pages)"
