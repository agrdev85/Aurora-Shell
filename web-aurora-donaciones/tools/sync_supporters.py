#!/usr/bin/env python3
import argparse
import json
import os
import sys
import urllib.parse
import urllib.request
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path

TIERS = [
    (50, "mecenas", "Mecenas"),
    (25, "patrocinador", "Patrocinador"),
    (10, "patron", "Patrón"),
    (5, "aliado", "Aliado"),
    (2, "semilla", "Semilla"),
]


def tier_for(amount: float):
    for min_amount, key, label in TIERS:
        if amount >= min_amount:
            return key, label
    return "semilla", "Semilla"


def fetch_verified(url: str, service_key: str):
    endpoint = url.rstrip("/") + "/rest/v1/donations?select=display_name,email,amount_usdt,anonymous,message,consent_public,status,verified_at,created_at&status=eq.verified&order=verified_at.asc"
    req = urllib.request.Request(endpoint, headers={"apikey": service_key, "Authorization": f"Bearer {service_key}"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.loads(resp.read().decode("utf-8"))


def aggregate(rows):
    grouped = {}
    for row in rows:
        if not row.get("consent_public", False):
            continue
        email = str(row.get("email", "")).strip().lower()
        if not email:
            continue
        amount = float(row.get("amount_usdt") or 0)
        g = grouped.setdefault(email, {
            "name": "Anónimo" if row.get("anonymous") else str(row.get("display_name") or "Anónimo").strip(),
            "anonymous": bool(row.get("anonymous")),
            "amount": 0.0,
            "message": str(row.get("message") or "").strip(),
            "since": str(row.get("verified_at") or row.get("created_at") or "")[:10],
        })
        g["amount"] += amount
        if not g["anonymous"] and not row.get("anonymous") and row.get("display_name"):
            g["name"] = str(row["display_name"]).strip()
        if row.get("anonymous"):
            g["anonymous"] = True
            g["name"] = "Anónimo"
        if row.get("message"):
            g["message"] = str(row["message"]).strip()
        date = str(row.get("verified_at") or row.get("created_at") or "")[:10]
        if date and (not g["since"] or date < g["since"]):
            g["since"] = date
    items = []
    for g in grouped.values():
        key, label = tier_for(g["amount"])
        items.append({
            "name": g["name"],
            "anonymous": g["anonymous"],
            "tier": key,
            "tier_label": label,
            "since": g["since"],
            "message": g["message"],
        })
    order = {k: i for i, (min_amount, k, _) in enumerate([(50,"mecenas","Mecenas"),(25,"patrocinador","Patrocinador"),(10,"patron","Patrón"),(5,"aliado","Aliado"),(2,"semilla","Semilla")])}
    items.sort(key=lambda x: (order.get(x["tier"], 99), x["since"], x["name"].lower()))
    return items


def render_supporters_md(items):
    if not items:
        return "- Aún no hay donantes verificados.\n"
    lines = []
    for item in items:
        label = item["tier_label"]
        name = item["name"]
        since = f" — desde {item['since']}" if item.get("since") else ""
        lines.append(f"- **{name}** ({label}){since}")
    return "\n".join(lines) + "\n"


def render_credits_md(items):
    eligible = [i for i in items if i["tier"] in {"mecenas", "patrocinador", "patron"}]
    if not eligible:
        return "- Aún no hay patrocinadores verificados (10+ USDT).\n"
    return "\n".join(f"- **{i['name']}** ({i['tier_label']})" for i in eligible) + "\n"


def replace_block(text, start, end, content):
    if start not in text or end not in text:
        raise RuntimeError(f"Missing markers {start} / {end}")
    before, rest = text.split(start, 1)
    _, after = rest.split(end, 1)
    return before + start + "\n" + content + end + after


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--input-json", help="Read rows from local JSON instead of Supabase")
    args = parser.parse_args()

    root = Path(__file__).resolve().parents[2]
    rows = []
    if args.input_json:
        rows = json.loads(Path(args.input_json).read_text())
    else:
        url = os.environ.get("SUPABASE_URL")
        key = os.environ.get("SUPABASE_SERVICE_ROLE_KEY")
        if not url or not key:
            print("Set SUPABASE_URL and SUPABASE_SERVICE_ROLE_KEY, or use --input-json.", file=sys.stderr)
            return 2
        rows = fetch_verified(url, key)

    items = aggregate(rows)
    public = {"updated": datetime.now(timezone.utc).date().isoformat(), "supporters": [
        {"name": i["name"], "anonymous": i["anonymous"], "tier": i["tier"], "tier_label": i["tier_label"], "since": i["since"], "message": i["message"]}
        for i in items
    ]}

    if args.write:
        (root / "web-aurora-donaciones/site/data/supporters.json").write_text(json.dumps(public, ensure_ascii=False, indent=2) + "\n")
        readme = (root / "README.md").read_text()
        readme = replace_block(readme, "<!-- supporters:start -->", "<!-- supporters:end -->", render_supporters_md(items))
        (root / "README.md").write_text(readme)
        credits = (root / "CREDITS.md").read_text()
        credits = replace_block(credits, "<!-- supporters:start -->", "<!-- supporters:end -->", render_credits_md(items))
        (root / "CREDITS.md").write_text(credits)
        print(f"updated {len(items)} supporters")
    else:
        print(json.dumps(public, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
