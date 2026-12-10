alter table public.voice_notes
    add column polished_title text,
    add column polished_note text,
    add column polish_error text;

grant update (polished_title, polished_note, polish_error)
    on public.voice_notes to service_role;
