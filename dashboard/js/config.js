// Where the dashboard finds the API.
// "" = same origin. That is the case locally (the API serves this folder) and on
// Vercel (vercel.json routes /api/* and /hubs/* to the API service).
// Only set a full URL (e.g. "https://my-api.example.com") if the API lives on a
// different domain; then also add this site to the API's Cors:AllowedOrigins.
window.MONKEYSPAW_CONFIG = {
  apiBaseUrl: "",
  pollSeconds: 15,
};
