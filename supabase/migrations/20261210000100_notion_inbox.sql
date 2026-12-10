alter table public.voice_notes
    add column notion_next_attempt_at timestamptz,
    add column notion_page_url text,
    add column notion_error text;

create index voice_notes_notion_pending_idx
    on public.voice_notes (notion_next_attempt_at)
    where notion_next_attempt_at is not null;

grant update (notion_next_attempt_at, notion_page_url, notion_error)
    on public.voice_notes to service_role;
