# RuptureCycleToChat_Plugin

English README: `README.md`

`RuptureCycleToChat_Plugin` est un plugin serveur dedie pour StarRupture. Il lit l'etat du cycle de rupture cote serveur et diffuse une charge utile structuree compacte dans le chat du jeu afin que des outils cote client puissent reconstruire le cycle en cours.

Le plugin est destine aux serveurs dedies. Il n'est pas necessaire sur un client standalone.

## Fonctionnalites

- lit le cycle de rupture directement depuis `UCrEnviroWaveSubsystem` cote serveur
- diffuse une charge utile compacte dans le chat natif du jeu
- renvoie l'etat courant aux joueurs qui rejoignent apres la premiere diffusion
- gere une fenetre de reannonce differee pour laisser le temps au HUD client de charger

## Format du payload

Le payload actuel est volontairement minimal et stable :

```text
[RUPTURE_CYCLE] seq=<n> wave=<Wave> stage=<Stage> step=<Step> elapsed=<seconds>
```

Exemple :

```text
[RUPTURE_CYCLE] seq=42 wave=Heat stage=Growback step=MoonPhase elapsed=179.774
```

Le payload est prefixe par `<Default>` avant l'envoi dans le systeme de chat pour forcer un style neutre a l'affichage.

## Etat du projet

Ce plugin a une responsabilite unique : exposer la verite serveur du cycle de rupture via un transport deja recu par les clients.

Il n'expose pas d'API HTTP et n'essaie pas d'ajouter un protocole reseau custom hors du pipeline natif du chat.

Pour les details de build et de developpement, voir `DEVELOPERS.md`.

## Configuration du plugin

Le plugin cree `Plugins/config/RuptureCycleToChat_Plugin.ini` avec :

```ini
[General]
Enabled=0

[Chat]
MessagePrefix=[RUPTURE_CYCLE]
PollIntervalMs=1000
ReannounceOnPlayerJoin=1
JoinInitialDelayMs=10000
JoinRepeatIntervalMs=5000
JoinRepeatDurationMs=45000

[Diagnostics]
VerboseLogs=0
```

- `Enabled` : active ou desactive le plugin (`1` ou `0`)
- `MessagePrefix` : prefixe ajoute a chaque payload structure
- `PollIntervalMs` : intervalle de polling de la rupture pendant `ChimeraMain`
- `ReannounceOnPlayerJoin` : rediffuse ou non le dernier etat connu aux joueurs qui rejoignent
- `JoinInitialDelayMs` : delai avant la premiere annonce declenchee par une connexion
- `JoinRepeatIntervalMs` : intervalle entre les annonces repetees declenchees par une connexion
- `JoinRepeatDurationMs` : duree totale de la fenetre de reannonce apres connexion
- `VerboseLogs` : active les logs detailles de cycle de vie et de diffusion

## Mode de deploiement

- installer `RuptureCycleToChat_Plugin.dll` sur le serveur dedie
- installer separement le consommateur cote client si besoin (par exemple `MapExtension_Plugin`)
- aucune interface web serveur n'est necessaire

## Licence

Le code du plugin est distribue sous licence MIT. Voir `LICENSE`.

Les composants tiers et references sont documentes dans `THIRD_PARTY_NOTICES.md`.

## Credits

- Merci a `AlienXAXS` pour `StarRupture-ModLoader`, le mod loader qui rend ce plugin possible :
  `https://github.com/AlienXAXS/StarRupture-ModLoader`
- Merci aux developpeurs de StarRupture pour le jeu lui-meme.

## Avertissement

Il s'agit d'un outil de modding. Utilisation a vos risques et perils.

Les auteurs ne peuvent pas etre tenus responsables d'eventuelles regressions, incompatibilites ou problemes serveur lies a son utilisation.
