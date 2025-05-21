#!/bin/bash

set -euo pipefail

FS="conteneur.fs"
EXEC="./pignoufs"

echo "> $EXEC mkfs \"$FS\" 20 6000"
$EXEC mkfs "$FS" 20 6000
echo ""

echo "> $EXEC cp \"$FS\" test_pignoufs.txt //test_simple"
$EXEC cp "$FS" test_pignoufs.txt //test_simple
echo ""

echo "> $EXEC cp \"$FS\" //test_simple //test_simple_copie"
$EXEC cp "$FS" //test_simple //test_simple_copie
echo ""

echo "> $EXEC ls \"$FS\""
$EXEC ls "$FS"
echo ""

echo "> $EXEC df \"$FS\""
$EXEC df "$FS"
echo ""

echo "> $EXEC afficher_superbloc \"$FS\""
$EXEC afficher_superbloc "$FS"
echo ""

echo "> $EXEC rm \"$FS\" //test_simple"
$EXEC rm "$FS" //test_simple
echo ""

echo "> $EXEC ls \"$FS\""
$EXEC ls "$FS"
echo ""

echo "> $EXEC chmod \"$FS\" //test_simple_copie -w"
$EXEC chmod "$FS" //test_simple_copie -w
echo ""

echo "> $EXEC add \"$FS\" test_add.txt //test_simple_copie"
$EXEC add "$FS" test_add.txt //test_simple_copie
echo ""

echo "> $EXEC chmod \"$FS\" //test_simple_copie +w"
$EXEC chmod "$FS" //test_simple_copie +w
echo ""

echo "> $EXEC add \"$FS\" test_add.txt //test_simple_copie"
$EXEC add "$FS" test_add.txt //test_simple_copie
echo ""

echo "> echo \"Message ajouté via addinput\" | $EXEC addinput \"$FS\" //test_simple_copie"
echo "Message ajouté via addinput" | $EXEC addinput "$FS" //test_simple_copie
echo ""

echo "> $EXEC fsck \"$FS\""
$EXEC fsck "$FS"
echo ""