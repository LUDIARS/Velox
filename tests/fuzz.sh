#!/bin/bash
# velox_fuzz_* を全部、4 つずつ並べて動かす。使い方: tests/fuzz.sh <実行ファイルのフォルダー> <秒>
set -u
cd "$(dirname "$0")/.." || exit 1
bin=$1
seconds=$2
logs=$(mktemp -d)
one() {
  name=$(basename "$1")
  rest=${name#velox_fuzz_}
  module=${rest%%_*}
  mkdir -p "$3/$name"
  # 新しく見つけた入力は 1 つ目のフォルダーに入る。取っておいたものは書き換えない。
  if "$1" -max_total_time="$2" -max_len=4000 -timeout=20 -artifact_prefix="$3/$name-" \
    "$3/$name" "fuzz/$module/corpus_${rest#*_}" > "$3/$name.log" 2>&1; then
    echo "ok   $name: $(grep -o 'Done [0-9]* runs' "$3/$name.log")"
  else
    echo "FAIL $name"
    tail -n 60 "$3/$name.log"
    # 止まった入力を、そのまま写せる形で出す。
    for found in "$3/$name"-*; do [ -f "$found" ] && base64 -w0 "$found" && echo; done
    exit 1
  fi
}
export -f one
printf '%s\n' "$bin"/velox_fuzz_* | xargs -P 4 -I{} bash -c 'one "$@"' _ {} "$seconds" "$logs"
