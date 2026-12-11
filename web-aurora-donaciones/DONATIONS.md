# Donaciones

Aurora Shell es un proyecto open source bajo licencia MIT. No hay edición Pro, funciones bloqueadas ni soporte de pago.

## Qué financian
- Tiempo de desarrollo y mantenimiento.
- Pruebas en hardware y máquinas virtuales.
- Infraestructura y servicios necesarios para el proyecto.

## Niveles
Los niveles se calculan por el total verificado acumulado (de por vida).

| USDT verificado | Nivel | Reconocimiento |
|---|---|---|
| 2–4 | Semilla | Nombre en la web (si autoriza) |
| 5–9 | Aliado | README + web |
| 10–24 | Patrón | README + web + CREDITS.md |
| 25–49 | Patrocinador | Logo/enlace en web + README + CREDITS.md |
| 50+ | Mecenas | Destacado principal + web + README + CREDITS.md |

Las donaciones son voluntarias y no reembolsables. No otorgan prioridad, soporte privado, control del roadmap ni beneficios dentro del software.

## Cómo donar
1. Envía **USDT por BEP20 (BNB Smart Chain)** a:

```text
0x40b0c9F670d07f7439AE291E9De9b0Bd8CeD4e6e
```

2. Verifica la red y el contrato USDT BEP20 antes de enviar:
`0x55d398326f99059fF775485246999027B3197955`
3. Registra la donación en la web: https://agrdev85.github.io/Aurora-Shell/#donar

## Verificación
- El registro se guarda en Supabase como `pending`.
- Se verifica manualmente en BscScan: red, contrato, destinatario, importe y hash único.
- Solo se publican donantes verificados y con consentimiento.
- El importe y el email no se publican.
- El hash de transacción se usa solo para verificación y no se publica.

## Privacidad
Datos recolectados por el formulario: nombre/alias público, email privado, importe, hash de transacción, mensaje opcional y consentimiento.

Uso: verificar la donación, calcular el nivel y contactar solo si hace falta aclarar algo.

No se publican email, importe ni hash. Puedes pedir corrección/eliminación de tus datos de contacto escribiendo al mantenedor del repositorio.

## Administración (Supabase)
1. Crea un proyecto Supabase.
2. Ejecuta `supabase/migrations/0001_donations.sql`.
3. Despliega `supabase/functions/donation-submit/index.ts`.
4. Configura secretos de la función:
   - `SUPABASE_URL`
   - `SUPABASE_SERVICE_ROLE_KEY`
5. En `site/config.js` coloca `SUPABASE_URL` y `SUPABASE_ANON_KEY` (anon, pública).
6. Para publicar donantes verificados:

```bash
export SUPABASE_URL="https://TU-PROYECTO.supabase.co"
export SUPABASE_SERVICE_ROLE_KEY="..."
python3 tools/sync_supporters.py --write
```

Esto actualiza `site/data/supporters.json`, `README.md` y `CREDITS.md`.
