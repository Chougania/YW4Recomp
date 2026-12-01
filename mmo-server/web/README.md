# Portail Yo-Kai World Online

Le portail est servi directement par le serveur Axum depuis le dossier `web/`.

## Fonctionnalités

- Création de compte avec pseudo et mot de passe.
- Connexion et déconnexion.
- Profil avec identifiant de compte et date de création.
- Vérification de l'état du serveur.
- Session navigateur conservée dans `sessionStorage` (elle disparaît à la fermeture de l'onglet).

## API utilisée

- `POST /api/v1/auth/register`
- `POST /api/v1/auth/login`
- `GET /api/v1/auth/me`
- `POST /api/v1/auth/logout`

Les pages du portail et l'API sont servies sur la même origine : aucun CORS n'est nécessaire en développement.

Le jeton de session est transmis en `Authorization: Bearer`. Il n'est jamais enregistré dans la base en clair : seul son SHA-256 est stocké.

Pour une mise en ligne publique, placer un reverse proxy HTTPS devant Axum, ajouter une limitation de débit sur l'inscription/connexion et migrer SQLite vers PostgreSQL avant une charge réelle.
