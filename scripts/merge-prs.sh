#!/usr/bin/env bash
# Merge upstream PR refs into a local "integrated" branch.
# Works locally and inside GitHub Actions (windows-2022 + Git Bash).
# Env:
#   PRS        comma/space separated PR numbers, applied in order
#   UPSTREAM   git URL used as `origin` (defaults to the current origin)
set -uo pipefail

PRS="${PRS:-23,87,59,56,55,33,32,22,7}"
REPORT="${REPORT:-merge-report.txt}"
: > "$REPORT"
log() { echo "$*" | tee -a "$REPORT"; }

git config user.name  "Lume Integration Builder"
git config user.email "builder@users.noreply.github.com"
git checkout -B integrated HEAD >>"$REPORT" 2>&1 || { log "FATAL: cannot create integrated branch"; exit 1; }

log "Base: $(git rev-parse --short HEAD)"
log "PR order: $PRS"
log ""

IFS=', ' read -ra LIST <<< "$PRS"
MERGED=()
SKIPPED=()
for n in "${LIST[@]}"; do
  [ -z "$n" ] && continue
  if ! git fetch origin "+refs/pull/$n/head:refs/remotes/pr/$n" --quiet >>"$REPORT" 2>&1; then
    log "SKIP   #$n  (cannot fetch refs/pull/$n/head)"
    SKIPPED+=("$n")
    continue
  fi
  if git merge --no-edit --no-ff "refs/remotes/pr/$n" -m "merge: PR #$n" >>"$REPORT" 2>&1; then
    log "MERGED #$n  ($(git rev-parse --short HEAD))"
    MERGED+=("$n")
    continue
  fi

  log "CONFLICT #$n on git merge, retrying 3-way patch application"
  git merge --abort >>"$REPORT" 2>&1 || true
  patch="$(mktemp)"
  if curl -fsSL --retry 3 "https://github.com/HloongDev/Lumedesktop/pull/$n.diff" -o "$patch" >>"$REPORT" 2>&1 \
      && git apply --3way --index "$patch" >>"$REPORT" 2>&1; then
    git commit -m "apply: PR #$n (3-way)" >>"$REPORT" 2>&1
    log "APPLIED #$n  (3-way)"
    MERGED+=("$n")
  else
    git reset --hard HEAD >>"$REPORT" 2>&1
    git clean -fd >>"$REPORT" 2>&1
    log "SKIPPED #$n  (unresolvable conflict, see merge-report.txt)"
    SKIPPED+=("$n")
  fi
  rm -f "$patch"
done

log ""
log "Merged : ${MERGED[*]:-none}"
log "Skipped: ${SKIPPED[*]:-none}"
log "Final HEAD: $(git rev-parse HEAD)"

if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  cat "$REPORT" >> "$GITHUB_STEP_SUMMARY"
fi
if [ -n "${GITHUB_OUTPUT:-}" ]; then
  echo "merged=${MERGED[*]}" >> "$GITHUB_OUTPUT"
  echo "skipped=${SKIPPED[*]}" >> "$GITHUB_OUTPUT"
  echo "head=$(git rev-parse HEAD)" >> "$GITHUB_OUTPUT"
fi
