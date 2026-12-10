create table public.voice_notes (
    id uuid primary key,
    created_at timestamptz not null default now(),
    duration_ms integer not null check (duration_ms between 300 and 30000),
    audio_path text not null unique,
    audio_sha256 text not null check (audio_sha256 ~ '^[0-9a-f]{64}$'),
    transcript text not null
);

alter table public.voice_notes enable row level security;
revoke all on public.voice_notes from anon, authenticated;
grant select, insert on public.voice_notes to service_role;

insert into storage.buckets (id, name, public, file_size_limit, allowed_mime_types)
values ('voice-note-audio', 'voice-note-audio', false, 960044, array['audio/wav'])
on conflict (id) do update set
    public = excluded.public,
    file_size_limit = excluded.file_size_limit,
    allowed_mime_types = excluded.allowed_mime_types;
