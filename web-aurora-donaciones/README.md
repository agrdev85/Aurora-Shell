# Web y donaciones Aurora (no subir)

Esta carpeta contiene todo lo de la página web y donaciones. **No se debe subir al repo** (está en `.gitignore`).

## Contenido
- `site/` — web estática para GitHub Pages (index, estilos, JS, assets, `supporters.json`).
- `supabase/` — migración SQL y Edge Function `donation-submit`.
- `tools/sync_supporters.py` — actualiza donantes verificados en `site/data/supporters.json`, `README.md` y `CREDITS.md` del repo.
- `pages.yml` — workflow de GitHub Pages (mover a `.github/workflows/pages.yml` si se va a publicar).
- `DONATIONS.md` — política de donaciones/verificación.

## Para publicarlo (manual)
1. Copia/mueve `site/` al lugar de publicación (o vuelve a sacarlo de esta carpeta).
2. Mueve `pages.yml` a `.github/workflows/pages.yml`.
3. Crea proyecto Supabase, ejecuta `supabase/migrations/0001_donations.sql`, despliega `supabase/functions/donation-submit/index.ts`.
4. Pon `SUPABASE_URL` y anon key en `site/config.js`.
5. Habilita GitHub Pages: Settings → Pages → Source: GitHub Actions.

Nota: el `README.md` principal del proyecto sí se queda en la raíz del repo.
