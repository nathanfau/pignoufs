#!/bin/bash

set -euo pipefail

FS="conteneur.fs"
EXEC="./pignoufs"

echo " Début du scénario de test complet :"
echo ""

echo "  On crée le système de fichiers :"
$EXEC mkfs "$FS" 20 6000
echo ""

echo "  On copie de test_pignoufs.txt vers //test_simple :"
$EXEC cp "$FS" test_pignoufs.txt //test_simple
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  On duplique //test_simple vers //test_simple_copie :"
$EXEC cp "$FS" //test_simple //test_simple_copie
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  Liste du contenu du FS :"
$EXEC ls "$FS"
echo ""

echo "  Affichage de l’espace disque :"
$EXEC df "$FS"
echo ""

echo "  Superbloc :"
$EXEC afficher_superbloc "$FS"
echo ""

echo "  Suppression de //test_simple..."
$EXEC rm "$FS" //test_simple
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  Nouvelle liste après suppression :"
$EXEC ls "$FS"
echo ""

echo "  Retrait des droits d’écriture sur //test_simple_copie :"
$EXEC chmod "$FS" //test_simple_copie -w
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  (Attendu) Échec de l'ajout sur un fichier non modifiable :"
$EXEC add "$FS" test_add.txt //test_simple_copie || echo "Échec prévu"
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  Restauration des droits d’écriture :"
$EXEC chmod "$FS" //test_simple_copie +w
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  Ajout autorisé :"
$EXEC add "$FS" test_add.txt //test_simple_copie
echo ""

echo " "
$EXEC sha1 "$FS"
echo ""

echo "  Ajout interactif simulé (test clavier) :"
echo "Hello from stdin" | $EXEC addinput "$FS" //test_simple_copie
echo ""



echo "  Test terminé avec succès."
