#!/bin/bash
# The macOS installer's postinstall script, run against a fake system folder
# with fake homes (nothing outside the given work folder is touched).
#   Tests/InstallerScriptTests.sh <postinstall> <work folder>
set -u
SCRIPT="$1"; W="$2/run-$$"; failures=0
mkdir -p "$W"; W=$(cd "$W" && pwd -P)
trap 'rm -rf "$W"' EXIT
check() { if eval "$1"; then echo "ok   $2"; else echo "FAIL $2"; failures=$((failures + 1)); fi; }
bundle() {   # <path> <identifier> <text>
    mkdir -p "$1/Contents/MacOS"; printf '%s' "$3" > "$1/Contents/MacOS/code"
    printf '<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleIdentifier</key><string>%s</string></dict></plist>' "$2" > "$1/Contents/Info.plist"
}
installed() {
    bundle "$1/Library/Audio/Plug-Ins/Components/ChordEngine.component" com.musicprod.chordengine.au new
    bundle "$1/Library/Audio/Plug-Ins/Components/ChordEngine Instrument.component" com.musicprod.chordengine.instrument.au new
    bundle "$1/Library/Audio/Plug-Ins/VST3/ChordEngine.vst3" com.musicprod.chordengine.vst3 new
}
run() { CHORDENGINE_TEST_ROOT="$1" /bin/bash "$SCRIPT" > "$1.log" 2>&1; }
count() { find "$1" -maxdepth 1 -name "$2" 2>/dev/null | grep -c .; }
OLD="Library/Application Support/Music-Prod/Old plug-ins"; AP=Library/Audio/Plug-Ins

R="$W/a"; installed "$R"
A="$R/Users/anna"; B="$R/Users/björn åke"; C="$R/Users/carl"
bundle "$A/$AP/Components/ChordEngine Instrument.component" com.musicprod.chordengine.instrument old-050
bundle "$A/$AP/Components/ChordEngine.component" com.musicprod.chordengine.au old-060
bundle "$A/$AP/VST3/ChordEngine.vst3" com.musicprod.chordenginefl old-051
bundle "$A/$AP/VST3/Music-Prod/My ChordEngine copy.vst3" com.musicprod.chordengine.vst3 old-sub
bundle "$A/$AP/Components/VYRE.component" com.musicprod.vyre other
bundle "$A/$AP/Components/ChordEngine Fake.component" com.someone.else other
bundle "$B/$AP/VST3/ChordEngine.vst3" com.musicprod.chordengine.vst3 old-b
mkdir -p "$C"
bundle "$R/$AP/Components/ChordEngine 2.component" com.musicprod.chordengine.au old-system
bundle "$R/$AP/VST3/ChordEngine FL.vst3" com.musicprod.chordenginefl old-fl
bundle "$R/$AP/VST3/Serum2.vst3" com.xferrecords.serum2 other
before=$(find "$R" -name code | grep -c .)
run "$R"; check "[ $? = 0 ]" "the script succeeds"; cat "$R.log"
for p in "Components/ChordEngine.component" "Components/ChordEngine Instrument.component" "VST3/ChordEngine.vst3"; do
    check "[ \"\$(cat \"$R/$AP/$p/Contents/MacOS/code\")\" = new ]" "system $p stays installed"
    check "[ ! -e \"$A/$AP/$p\" ]" "anna's $p is out of the plug-in folder"
done
check "[ ! -e \"$A/$AP/VST3/Music-Prod/My ChordEngine copy.vst3\" ]" "a renamed copy in a sub-folder goes too"
check "[ $(count "$A/$OLD" '*(old, *') = 4 ]" "all four are in her backup folder"
check "[ \"$(cat "$A/$OLD"/ChordEngine\ Instrument\ \(old,*.component/Contents/MacOS/code)\" = old-050 ]" "whole, with their content"
check "[ -d \"$A/$AP/Components/VYRE.component\" ] && [ -d \"$A/$AP/Components/ChordEngine Fake.component\" ]" "other plug-ins stay"
check "[ $(count "$B/$OLD" 'ChordEngine (old, *.vst3') = 1 ]" "a home with spaces and accents works"
check "[ ! -e \"$C/Library\" ]" "a home without ChordEngine is not touched"
check "[ $(count "$R/$OLD" '*(old, *') = 2 ] && [ ! -e \"$R/$AP/VST3/ChordEngine FL.vst3\" ]" "duplicates in the system folders under other names go"
check "[ -d \"$R/$AP/VST3/Serum2.vst3\" ]" "another maker's system plug-in stays"
check "[ $(find "$R" -name code | grep -c .) = $before ]" "nothing was deleted"
check "[ -z \"$(find "$R" -path "*/$OLD/*" -prune -o -path "*/$AP/*" -name '*(old,*' -print)\" ]" "no backup lies in a plug-in folder"
run "$R"; check "[ ! -s \"$R.log\" ] && [ $(count "$A/$OLD" '*(old, *') = 4 ]" "a second run does nothing"
bundle "$A/$AP/VST3/ChordEngine.vst3" com.musicprod.chordengine.vst3 old-again
run "$R"; check "[ $(count "$A/$OLD" '*(old, *') = 5 ]" "a later copy is kept beside the first ones"

R="$W/links"; installed "$R"; D="$R/Users/dora"
mkdir -p "$D/Library/Audio/Plug-Ins/VST3" "$R/Users/eva/Library/Audio" "$R/Users/finn/Library/Application Support" "$W/outside"
ln -s "$R/$AP/Components" "$D/$AP/Components"
ln -s "$R/$AP/VST3/ChordEngine.vst3" "$D/$AP/VST3/ChordEngine.vst3"
ln -s "$R/$AP" "$R/Users/eva/Library/Audio/Plug-Ins"
ln -s "$R/Users/anna" "$R/Users/linked"
ln -s "$W/outside" "$R/Users/finn/Library/Application Support/Music-Prod"
bundle "$R/Users/finn/$AP/VST3/ChordEngine.vst3" com.musicprod.chordengine.vst3 old
run "$R"; check "[ $? = 0 ]" "links: the script succeeds"
check "[ -d \"$R/$AP/Components/ChordEngine.component\" ] && [ -d \"$R/$AP/VST3/ChordEngine.vst3\" ]" "links into the system folder never move the installed copy"
check "[ -d \"$R/Users/finn/$AP/VST3/ChordEngine.vst3\" ] && [ -z \"$(ls "$W/outside")\" ]" "a linked backup folder is refused, the copy stays"

R="$W/missing"; installed "$R"; rm -rf "$R/$AP/VST3/ChordEngine.vst3"
bundle "$R/Users/gun/$AP/VST3/ChordEngine.vst3" com.musicprod.chordengine.vst3 old
run "$R"; check "[ -d \"$R/Users/gun/$AP/VST3/ChordEngine.vst3\" ]" "without the new plug-in in place nothing is moved"

# On the real start disk the base is "" (the runs above never use it).
eval "$(sed -n '/^no_links()/,/^}/p' "$SCRIPT")"
check "no_links '' /Library/Audio/Plug-Ins/VST3 && ! no_links '' /etc/hosts && ! no_links /Users /Library/Audio" "the start disk as base: ends, and sees links"

echo "$failures failure(s)"; [ $failures = 0 ]
