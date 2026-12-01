const API = "/api/v1";
const $ = (id) => document.getElementById(id);
const TOKEN_KEY = "ywo-session";
let mode = "login";

function setMode(next) {
  mode = next;
  $("login-tab").classList.toggle("active", mode === "login");
  $("register-tab").classList.toggle("active", mode === "register");
  $("login-tab").setAttribute("aria-selected", String(mode === "login"));
  $("register-tab").setAttribute("aria-selected", String(mode === "register"));
  $("form-title").textContent = mode === "login" ? "Bienvenue, voyageur." : "Rejoins l'aventure.";
  $("form-subtitle").textContent = mode === "login"
    ? "Connecte-toi pour retrouver ton compte."
    : "Crée ton compte pour rejoindre le monde partagé.";
  $("submit-label").textContent = mode === "login" ? "Se connecter" : "Créer mon compte";
  $("password-hint").textContent = mode === "login"
    ? "Utilise le mot de passe de ton compte Yo-Kai World Online."
    : "12 caractères minimum. Garde-le précieusement : tu l'utiliseras aussi en jeu.";
  $("password").setAttribute("autocomplete", mode === "login" ? "current-password" : "new-password");
  $("form-error").hidden = true;
}

async function api(path, options = {}) {
  const token = sessionStorage.getItem(TOKEN_KEY);
  const headers = { "Content-Type": "application/json", ...(options.headers || {}) };
  if (token) headers.Authorization = `Bearer ${token}`;
  const response = await fetch(API + path, { ...options, headers });
  if (response.status === 204) return null;
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || `Erreur serveur (${response.status})`);
  return data;
}

function showError(message) {
  $("form-error").textContent = message;
  $("form-error").hidden = false;
}

function showProfile(profile) {
  $("auth-view").hidden = true;
  $("profile-view").hidden = false;
  $("profile-name").textContent = profile.username;
  $("profile-id").textContent = profile.account_id;
  $("profile-created").textContent = new Date(profile.created_at * 1000).toLocaleDateString("fr-FR", {
    day: "2-digit", month: "long", year: "numeric"
  });
}

async function restoreSession() {
  const token = sessionStorage.getItem(TOKEN_KEY);
  if (!token) return;
  try {
    showProfile(await api("/auth/me"));
  } catch {
    sessionStorage.removeItem(TOKEN_KEY);
  }
}

$("login-tab").addEventListener("click", () => setMode("login"));
$("register-tab").addEventListener("click", () => setMode("register"));
$("toggle-password").addEventListener("click", () => {
  const field = $("password");
  field.type = field.type === "password" ? "text" : "password";
});
$("auth-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("form-error").hidden = true;
  const username = $("username").value.trim();
  const password = $("password").value;
  if (!/^[A-Za-z0-9_-]{3,24}$/.test(username)) return showError("L'identifiant doit contenir 3 à 24 lettres, chiffres, tirets ou underscores.");
  if (password.length < 12 || new TextEncoder().encode(password).length > 128) return showError("Le mot de passe doit faire entre 12 et 128 octets.");
  const button = $("submit-button");
  button.disabled = true;
  $("submit-label").textContent = mode === "login" ? "Connexion…" : "Création…";
  try {
    const data = await api(mode === "login" ? "/auth/login" : "/auth/register", {
      method: "POST", body: JSON.stringify({ username, password })
    });
    sessionStorage.setItem(TOKEN_KEY, data.token);
    showProfile(await api("/auth/me"));
    $("password").value = "";
  } catch (error) {
    showError(error.message);
    $("submit-label").textContent = mode === "login" ? "Se connecter" : "Créer mon compte";
  } finally {
    button.disabled = false;
  }
});
$("logout-button").addEventListener("click", async () => {
  try { await api("/auth/logout", { method: "POST" }); } catch { /* local sign-out still clears this browser */ }
  sessionStorage.removeItem(TOKEN_KEY);
  $("profile-view").hidden = true;
  $("auth-view").hidden = false;
  $("password").value = "";
  setMode("login");
});
async function checkHealth() {
  try {
    const response = await fetch("/health", { cache: "no-store" });
    if (!response.ok) throw new Error("offline");
    $("status-dot").parentElement.classList.add("ok");
    $("status-label").textContent = "Serveur disponible";
  } catch {
    $("status-label").textContent = "Serveur indisponible";
  }
}
setMode("login");
checkHealth();
restoreSession();
