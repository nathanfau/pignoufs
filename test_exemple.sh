#!/bin/bash

set -euo pipefail

FS="conteneur.fs"
EXEC="./pignoufs"

pause() {
    read -p "⏸Appuyez sur Entrée pour continuer..."
}

echo "> $EXEC mkfs \"$FS\" 50 20000"
$EXEC mkfs "$FS" 50 20000
pause
echo ""

echo "> $EXEC afficher_superbloc \"$FS\""
$EXEC afficher_superbloc "$FS"
pause
echo ""

echo "> $EXEC cp \"$FS\" test_pignoufs.txt //test_simple"
$EXEC cp "$FS" test_pignoufs.txt //test_simple
pause
echo ""

echo "> $EXEC cat \"$FS\" //test_simple"
$EXEC cat "$FS" //test_simple
pause
echo ""

echo "> $EXEC cp \"$FS\" //test_simple //test_simple_copie"
$EXEC cp "$FS" //test_simple //test_simple_copie
pause
echo ""

echo "> $EXEC cat \"$FS\" //test_simple_copie"
$EXEC cat "$FS" //test_simple_copie
pause
echo ""

echo "> $EXEC ls \"$FS\""
$EXEC ls "$FS"
pause
echo ""

echo "> $EXEC ls \"$FS\" -l"
$EXEC ls "$FS" -l
pause
echo ""

echo "> $EXEC cp \"$FS\" //test_simple soutenance"
$EXEC cp "$FS" //test_simple soutenance
pause
echo ""

echo "> $EXEC df \"$FS\""
$EXEC df "$FS"
pause
echo ""

echo "> $EXEC rm \"$FS\" //test_simple"
$EXEC rm "$FS" //test_simple
pause
echo ""

echo "> $EXEC ls \"$FS\""
$EXEC ls "$FS"
pause
echo ""

echo "> $EXEC chmod \"$FS\" //test_simple_copie -w"
$EXEC chmod "$FS" //test_simple_copie -w
pause
echo ""

echo "> $EXEC add \"$FS\" test_add.txt //test_simple_copie"
$EXEC add "$FS" test_add.txt //test_simple_copie
pause
echo ""

echo "> $EXEC chmod \"$FS\" //test_simple_copie +w"
$EXEC chmod "$FS" //test_simple_copie +w
pause
echo ""

echo "> $EXEC add \"$FS\" test_add.txt //test_simple_copie"
$EXEC add "$FS" test_add.txt //test_simple_copie
pause
echo ""

echo "> $EXEC cat \"$FS\" //test_simple_copie"
$EXEC cat "$FS" //test_simple_copie
pause
echo ""

echo "> echo \"Message ajouté via addinput\" | $EXEC addinput \"$FS\" //test_simple_copie"
echo "Message ajouté via addinput" | $EXEC addinput "$FS" //test_simple_copie
pause
echo ""

echo "> $EXEC cat \"$FS\" //test_simple_copie"
$EXEC cat "$FS" //test_simple_copie
pause
echo ""

echo "> $EXEC fsck \"$FS\""
$EXEC fsck "$FS"
pause
echo ""
