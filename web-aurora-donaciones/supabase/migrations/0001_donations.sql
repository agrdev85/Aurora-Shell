create extension if not exists pgcrypto;

create table if not exists public.donations (
  id uuid primary key default gen_random_uuid(),
  created_at timestamptz not null default now(),
  display_name text not null check (char_length(trim(display_name)) between 2 and 60),
  email text not null check (char_length(trim(email)) between 5 and 120),
  amount_usdt numeric(12,2) not null check (amount_usdt >= 2),
  network text not null default 'BEP20' check (network = 'BEP20'),
  tx_hash text not null unique check (tx_hash ~* '^0x[a-f0-9]{64}$'),
  message text check (message is null or char_length(message) <= 140),
  consent_public boolean not null default false,
  anonymous boolean not null default false,
  status text not null default 'pending' check (status in ('pending', 'verified', 'rejected')),
  verified_at timestamptz,
  notes text
);

create index if not exists donations_status_created_idx on public.donations (status, created_at desc);
create index if not exists donations_email_idx on public.donations (lower(email));

alter table public.donations enable row level security;

-- No policies for anon/authenticated: only service_role (Edge Function / admin) can access.
