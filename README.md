Ce travail correspond à un projet de Programmation Système Avancée du M1 MIC de l'Université Paris Cité.

# Pignoufs

Pignoufs est l'acronyme de 'Projet Informatique de Gestation d’un Nouvel Outil Ultrav ́erifi ́e de File System'
Le but de ce projet est d'offrir un aperçu des mécanismes basiques de gestion de blocs, d'inodes et de cohérence, sans recourir aux appels noyau classiques.

**Auteurs :** Dos Santos Jonas et Nathan Fauvelle-Aymar.

---

## 3 Fonctions implémentées

Pignoufs propose les commandes suivantes :

### pignoufs mkfs:
* Initialise le conteneur de taille `nb_blocs` x 4096 octets.
* Crée le superbloc, les bitmaps et réserve l'espace pour les inodes.
* Calcule et stocke un hachage SHA-1 du superbloc, du bitmap, des inodes et des blocs de données (la plupart de ces blocs sont vides et ont le même SHA1).

### pignoufs_ls:
* Parcourt la table des inodes pour lister les fichiers existants.
* L'option `"-l"` existe et a le comportement attendu.

### pignoufs df:
* Calcule et affiche le nombre de blocs libres à l'aide du superbloc.

### pignoufs_cp:
* Copie un fichier interne ou externe pour écraser ou créer un fichier interne ayant son même contenu.
* Met à jour le hachage SHA-1 de chaque bloc copié.

### pignoufs_rm:
* Supprime un fichier, libère les blocs alloués et remet à zéro l'inode.

### pignoufs_chmod:
* Modifie les permissions lecture/écriture dans l'inode (`+w`, `-w`, `+r`, `-r`).

### pignoufs_lock:
* Pose un verrou de lecture ou d'écriture sur l'ensemble d'un fichier (inode + données).

### pignoufs_cat:
* Affiche le contenu d'un fichier interne dans la sortie standard.

### pignoufs_add:
* Ajoute le contenu d'un fichier externe à la suite d'un fichier interne.

### pignoufs_addinput:
* Lis l'entrée standard, attend un signal **`CTRL+D`**, et ajoute ce qui a été écrit dans l'entrée standard à la suite d'un fichier interne.

### pignoufs_input:
* Lis l'entrée standard, attend un signal **`CTRL+D`**, et crée un fichier interne avec ce qui a été écrit dans l'entrée standard.

### pignoufs_fsck:
* Lance un thread de vérification des SHA1 sur l'ensemble du conteneur, plus précisément, sur le superbloc, le bitmap, les inodes, et les fichiers trouvés.
* Vérifie si les blocs déclarés libres (dans le bitmap ou dans les flags si ce sont des inodes) le sont bien. Si ce n'est pas le cas, on affiche la localisation de l'erreur (utile avec `corrupt.c`).
* Vérifie le *magic number* de notre conteneur.

---

## 4 Choix d'implémentation

### 4.1 SHA-1
En ce qui concerne le SHA-1, nous avons opté pour une **implémentation manuelle** reposant sur les normes NIST et largement inspirée du travail étudié dans un autre projet.

### 4.2 Lock et Concurrence
Le mécanisme de verrouillage garantit la cohérence en situation concurrente :
1.  Chacune de nos fonctions pose un (ou des) verrou(s) sur les blocs qu'elles utilisent. Ces verrous sont généralement bloquants mais il existe des cas où ils ne le sont pas (par exemple pour les threads de vérifications).
2.  Les verrous utilisent `fcntl` et sont posés sur des **fichiers** (non pas sur des blocs, ni sur tout le conteneur).
3.  La commande `pignoufs_lock` appelle `pause()` et attend que le verrou soit relâché par un signal (`Ctrl+C`).

---

## 5 Tests

Le `Makefile` compile correctement. On notera juste la présence d'un **warning** concernant une variable du fichier `corrupt.c` fourni, nous avons décidé de ne pas modifier celui-ci.

Pour lancer un premier test, il suffit d'appeler `make exemple`. Ce test montre la plupart des fonctionnalités mises en place.