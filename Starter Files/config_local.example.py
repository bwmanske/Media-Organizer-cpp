"""
config_local.py - LOCAL secrets (gitignored, never committed)
=============================================================================
This is a TEMPLATE. To use it:

    copy src\\config_local.example.py src\\config_local.py

then fill in your keys below. src\\config_local.py is listed in .gitignore,
so your keys will never be committed or published.

Precedence: environment variables win over this file.
  - PowerShell (current session):  $env:TVDB_API_KEY = "..."
  - PowerShell (persisted):        setx TVDB_API_KEY "..."
  - cmd:                           set TVDB_API_KEY=...

Get free keys:
  - TheTVDB v4:  https://thetvdb.com
  - TMDB:        https://www.themoviedb.org/settings/api
  - OpenRouter:  https://openrouter.ai/keys
=============================================================================
"""

TVDB_API_KEY = ""
TVDB_PIN = ""
TMDB_API_KEY = ""

# LLM fallback (OpenRouter). Env var name: OPENROUTER_API_KEY
OPENROUTER_API_KEY = ""
