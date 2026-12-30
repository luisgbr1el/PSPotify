#!/usr/bin/env python3
"""
Helper de login OAuth2 PKCE para o PSPotify.
Roda localmente em 127.0.0.1:8888 no PC, captura o callback do Spotify
automaticamente e gera config.json + auth.json para copiar para:
  ms0:/PSP/GAME/PSPotify/
"""

import base64
import hashlib
import http.server
import json
import os
import secrets
import sys
import urllib.parse
import urllib.request
import webbrowser

REDIRECT_URI = "http://127.0.0.1:8888/callback"
SCOPES = "user-read-private playlist-read-private playlist-read-collaborative user-library-read user-modify-playback-state user-read-playback-state streaming"


def b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def main():
    client_id = input("Cole o Client ID do seu app no Spotify Dashboard: ").strip()
    if not client_id:
        print("Client ID vazio.")
        sys.exit(1)

    verifier = b64url(secrets.token_bytes(48))
    challenge = b64url(hashlib.sha256(verifier.encode("ascii")).digest())

    auth_url = (
        "https://accounts.spotify.com/authorize?"
        + urllib.parse.urlencode(
            {
                "client_id": client_id,
                "response_type": "code",
                "redirect_uri": REDIRECT_URI,
                "code_challenge_method": "S256",
                "code_challenge": challenge,
                "scope": SCOPES,
            }
        )
    )

    captured = {"code": None, "error": None}

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path != "/callback":
                self.send_response(404)
                self.end_headers()
                return
            qs = urllib.parse.parse_qs(parsed.query)
            if "code" in qs:
                captured["code"] = qs["code"][0]
                body = b"<h2>PSPotify autorizado! Pode fechar esta aba e voltar ao terminal.</h2>"
                self.send_response(200)
            else:
                captured["error"] = qs.get("error", ["unknown"])[0]
                body = b"<h2>Erro na autorizacao. Verifique o terminal.</h2>"
                self.send_response(400)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, format, *args):
            pass

    server = http.server.HTTPServer(("127.0.0.1", 8888), Handler)
    print("\nAbrindo navegador para autorizar no Spotify...")
    print("Se nao abrir automaticamente, acesse:\n", auth_url)
    webbrowser.open(auth_url)

    while captured["code"] is None and captured["error"] is None:
        server.handle_request()
    server.server_close()

    if captured["error"]:
        print("Erro:", captured["error"])
        sys.exit(1)

    payload = urllib.parse.urlencode(
        {
            "grant_type": "authorization_code",
            "code": captured["code"],
            "redirect_uri": REDIRECT_URI,
            "client_id": client_id,
            "code_verifier": verifier,
        }
    ).encode("ascii")

    req = urllib.request.Request(
        "https://accounts.spotify.com/api/token",
        data=payload,
        headers={"Content-Type": "application/x-www-form-urlencoded"},
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        tok = json.loads(resp.read().decode("utf-8"))

    out_dir = os.path.dirname(os.path.abspath(__file__))
    config_path = os.path.join(out_dir, "config.json")
    auth_path = os.path.join(out_dir, "auth.json")

    with open(config_path, "w", encoding="utf-8") as f:
        json.dump({"client_id": client_id}, f, indent=2)

    import time

    with open(auth_path, "w", encoding="utf-8") as f:
        json.dump(
            {
                "access_token": tok["access_token"],
                "refresh_token": tok.get("refresh_token", ""),
                "expires_at": int(time.time()) + int(tok.get("expires_in", 3600)) - 60,
            },
            f,
            indent=2,
        )

    print("\nPronto! Arquivos gerados:")
    print(" -", config_path)
    print(" -", auth_path)
    print("\nCopie ambos para: ms0:/PSP/GAME/PSPotify/ no seu Memory Stick.")


if __name__ == "__main__":
    main()
