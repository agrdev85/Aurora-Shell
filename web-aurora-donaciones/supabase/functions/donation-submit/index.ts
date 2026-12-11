import { createClient } from "https://esm.sh/@supabase/supabase-js@2";

const corsHeaders = {
  "Access-Control-Allow-Origin": "https://agrdev85.github.io",
  "Access-Control-Allow-Headers": "authorization, x-client-info, apikey, content-type",
  "Access-Control-Allow-Methods": "POST, OPTIONS",
};

function json(body: unknown, status = 200) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { ...corsHeaders, "Content-Type": "application/json" },
  });
}

function isEmail(value: string) {
  return /^[^\s@]+@[^\s@]+\.[^\s@]+$/.test(value);
}

function isTxHash(value: string) {
  return /^0x[a-fA-F0-9]{64}$/.test(value);
}

Deno.serve(async (req) => {
  if (req.method === "OPTIONS") return new Response("ok", { headers: corsHeaders });
  if (req.method !== "POST") return json({ error: "Method not allowed" }, 405);

  const origin = req.headers.get("origin") || "";
  const allowed = new Set(["https://agrdev85.github.io", "http://localhost:8000", "http://127.0.0.1:8000"]);
  if (origin && !allowed.has(origin)) return json({ error: "Origin not allowed" }, 403);

  let payload: Record<string, unknown>;
  try {
    payload = await req.json();
  } catch {
    return json({ error: "JSON inválido" }, 400);
  }

  const website = String(payload.website || "").trim();
  if (website) return json({ ok: true });

  const displayName = String(payload.display_name || "").trim();
  const email = String(payload.email || "").trim().toLowerCase();
  const amount = Number(payload.amount_usdt);
  const network = String(payload.network || "").trim().toUpperCase();
  const txHash = String(payload.tx_hash || "").trim();
  const message = String(payload.message || "").trim();
  const consentPublic = Boolean(payload.consent_public);
  const anonymous = Boolean(payload.anonymous);

  if (displayName.length < 2 || displayName.length > 60) return json({ error: "Nombre inválido" }, 400);
  if (!isEmail(email) || email.length > 120) return json({ error: "Email inválido" }, 400);
  if (!Number.isFinite(amount) || amount < 2 || amount > 1000000) return json({ error: "Importe inválido" }, 400);
  if (network !== "BEP20") return json({ error: "Red inválida" }, 400);
  if (!isTxHash(txHash)) return json({ error: "Hash inválido" }, 400);
  if (message.length > 140) return json({ error: "Mensaje demasiado largo" }, 400);
  if (!consentPublic) return json({ error: "Falta consentimiento" }, 400);

  const url = Deno.env.get("SUPABASE_URL");
  const serviceRole = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY");
  if (!url || !serviceRole) return json({ error: "Servidor no configurado" }, 500);

  const supabase = createClient(url, serviceRole, { auth: { persistSession: false } });
  const { error } = await supabase.from("donations").insert({
    display_name: displayName,
    email,
    amount_usdt: amount,
    network: "BEP20",
    tx_hash: txHash,
    message: message || null,
    consent_public: consentPublic,
    anonymous,
    status: "pending",
  });

  if (error) {
    if (error.code === "23505") return json({ error: "Ese hash ya fue registrado." }, 409);
    return json({ error: "No se pudo guardar el registro" }, 500);
  }

  return json({ ok: true });
});
