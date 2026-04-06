# RuptureCycleToChat_Plugin

English README: `README.md`

`RuptureCycleToChat_Plugin` est un plugin serveur dedie pour StarRupture. Il lit l'etat du cycle de rupture cote serveur et repond aux requetes d'info rupture via le chat du jeu afin que des outils cote client puissent reconstruire le cycle en cours.

Le plugin est destine aux serveurs dedies. Il n'est pas necessaire sur un client standalone.

## Fonctionnalites

- lit le cycle de rupture directement depuis `UCrEnviroWaveSubsystem` cote serveur
- intercepte la commande de chat client `get info arcadia`
- repond avec une charge utile compacte dans le chat natif du jeu
- reutilise un `PlayerState` existant comme emetteur de la reponse
- met en file puis retente brievement la reponse si aucun sender de chat valide n'est encore disponible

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

## Flux requete/reponse

Le plugin ne fait plus de polling ni de diffusion automatique des mises a jour de rupture.

Flux actuel :

- le consommateur cote client envoie `get info arcadia` via `ServerChatCommit`
- le plugin serveur capture la requete via un hook `ProcessEvent`
- il lit l'etat courant depuis `UCrEnviroWaveSubsystem`
- il repond une seule fois dans le chat avec le payload structure ci-dessus
- si aucun `PlayerState` valide n'est encore disponible, il met la reponse en file et retente depuis les chemins world-ready, tick et player join

## Etat du projet

Ce plugin a une responsabilite unique : exposer a la demande la verite serveur du cycle de rupture via un transport deja recu par les clients.

Il n'expose pas d'API HTTP et n'essaie pas d'ajouter un protocole reseau custom hors du pipeline natif du chat.

Pour les details de build et de developpement, voir `DEVELOPERS.md`.

## Configuration du plugin

Le plugin cree `Plugins/config/RuptureCycleToChat_Plugin.ini` avec :

```ini
[General]
Enabled=0

[Chat]
MessagePrefix=[RUPTURE_CYCLE]

[Diagnostics]
VerboseLogs=0
```

- `Enabled` : active ou desactive le plugin (`1` ou `0`)
- `MessagePrefix` : prefixe ajoute a chaque payload structure
- `VerboseLogs` : active les logs detailles de cycle de vie, de hook et de reponse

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
