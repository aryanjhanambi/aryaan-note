import { polishTranscript, type PolishedNote } from "./polish.ts"

type NotionSettings = { token: string; dataSourceId: string }
type PendingNote = {
  id: string
  created_at: string
  transcript: string
  polished_title: string | null
  polished_note: string | null
  polish_error: string | null
}
type NotionPage = { url: string }
type DeliveryUpdate = {
  notion_next_attempt_at?: string | null
  notion_page_url?: string
  notion_error?: string | null
  polished_title?: string
  polished_note?: string
  polish_error?: string | null
}

declare const EdgeRuntime: { waitUntil(task: Promise<void>): void }

export function readNotionSettings(): NotionSettings | null {
  const token = Deno.env.get("NOTION_TOKEN")?.trim()
  const id = Deno.env.get("NOTION_DATA_SOURCE_ID")?.trim().replaceAll("-", "")
  if (!token && !id) return null
  if (!token || !id || !/^[0-9a-f]{32}$/i.test(id)) {
    console.warn("Notion delivery needs NOTION_TOKEN and a valid NOTION_DATA_SOURCE_ID")
    return null
  }
  const dataSourceId = id.replace(/^(\w{8})(\w{4})(\w{4})(\w{4})(\w{12})$/, "$1-$2-$3-$4-$5")
  return { token, dataSourceId }
}

async function getOrCreatePage(
  settings: NotionSettings,
  note: PendingNote,
  polished: PolishedNote | null,
): Promise<NotionPage> {
  const headers = {
    Authorization: `Bearer ${settings.token}`,
    "Notion-Version": "2026-12-01",
    "Content-Type": "application/json",
  }

  // A retry can follow a successful Notion write whose response never arrived.
  const search = await fetch(`https://api.notion.com/v1/data_sources/${settings.dataSourceId}/query`, {
    method: "POST",
    headers,
    body: JSON.stringify({
      filter: { property: "Note ID", rich_text: { equals: note.id } },
      page_size: 1,
    }),
    signal: AbortSignal.timeout(8_000),
  })
  if (!search.ok) throw new Error(`Notion inbox query returned HTTP ${search.status}`)
  const { results }: { results: NotionPage[] } = await search.json()
  if (results[0]?.url) return results[0]

  const text = (content: string) => ({ type: "text", text: { content } })
  const heading = (content: string) => ({
    object: "block",
    type: "heading_2",
    heading_2: { rich_text: [text(content)] },
  })
  const paragraph = (content: string) => ({
    object: "block",
    type: "paragraph",
    // Chunk text items below Notion's per-item limit without creating new paragraph breaks.
    paragraph: { rich_text: (content.match(/[\s\S]{1,900}/gu) ?? []).map(text) },
  })
  let title = (polished?.title ?? note.transcript).replace(/\s+/g, " ").trim() || "Voice note"
  const titleCharacters = Array.from(title)
  const titleLimit = 72
  if (titleCharacters.length > titleLimit) {
    const preview = titleCharacters.slice(0, titleLimit - 1).join("")
    const lastSpace = preview.lastIndexOf(" ")
    const endsAtWord = titleCharacters[titleLimit - 1] === " "
    title = `${endsAtWord || lastSpace < 0 ? preview : preview.slice(0, lastSpace)}…`
  }
  const polishedBlocks = polished ? [heading("Polished note"), paragraph(polished.note)] : []
  const create = await fetch("https://api.notion.com/v1/pages", {
    method: "POST",
    headers,
    body: JSON.stringify({
      parent: { type: "data_source_id", data_source_id: settings.dataSourceId },
      properties: {
        Name: { title: [text(title)] },
        "Note ID": { rich_text: [text(note.id)] },
      },
      children: [
        paragraph(`Synced from Aryaan Note at ${note.created_at}`),
        ...polishedBlocks,
        heading("Original transcript"),
        paragraph(note.transcript || "No speech transcribed."),
      ],
    }),
    signal: AbortSignal.timeout(8_000),
  })
  if (!create.ok) throw new Error(`Notion page creation returned HTTP ${create.status}`)
  const page: NotionPage = await create.json()
  if (!page.url) throw new Error("Notion returned a page without a URL")
  return page
}

async function deliverPendingNotes(
  endpoint: string,
  adminHeaders: HeadersInit,
  settings: NotionSettings,
  openaiKey: string,
) {
  const dueAt = new Date().toISOString()
  const due = new URLSearchParams({
    select: "id,created_at,transcript,polished_title,polished_note,polish_error",
    notion_next_attempt_at: `lte.${dueAt}`,
    order: "notion_next_attempt_at.asc",
    limit: "3",
  })
  const response = await fetch(`${endpoint}?${due}`, { headers: adminHeaders, signal: AbortSignal.timeout(8_000) })
  if (!response.ok) throw new Error(`Notion queue read returned HTTP ${response.status}`)
  const notes: PendingNote[] = await response.json()

  const headers = new Headers(adminHeaders)
  headers.set("Content-Type", "application/json")
  headers.set("Prefer", "return=representation")
  const update = async (id: string, attemptFilter: string, values: DeliveryUpdate) => {
    const filter = new URLSearchParams({ id: `eq.${id}`, notion_next_attempt_at: attemptFilter, select: "id" })
    const result = await fetch(`${endpoint}?${filter}`, {
      method: "PATCH",
      headers,
      body: JSON.stringify(values),
      signal: AbortSignal.timeout(8_000),
    })
    if (!result.ok) throw new Error(`Notion delivery status update returned HTTP ${result.status}`)
    const updated: { id: string }[] = await result.json()
    return updated.length > 0
  }

  for (const note of notes) {
    const leaseUntil = new Date(Date.now() + 120_000).toISOString()
    // Only one concurrent request may claim a note. If it stops, the claim expires.
    if (!await update(note.id, `lte.${dueAt}`, { notion_next_attempt_at: leaseUntil })) continue
    try {
      let polished: PolishedNote | null = note.polished_title && note.polished_note
        ? { title: note.polished_title, note: note.polished_note }
        : null
      if (!polished && !note.polish_error && note.transcript.trim()) {
        let cleanup: DeliveryUpdate
        try {
          polished = await polishTranscript(openaiKey, note.transcript)
          cleanup = { polished_title: polished.title, polished_note: polished.note, polish_error: null }
        } catch (error) {
          const message = error instanceof Error ? error.message : "AI cleanup failed"
          console.error(`AI cleanup for ${note.id}: ${message}`)
          cleanup = { polish_error: message }
        }
        // Save the chosen content before exporting so delivery retries reuse it.
        if (!await update(note.id, `eq.${leaseUntil}`, cleanup)) continue
      }
      const page = await getOrCreatePage(settings, note, polished)
      await update(note.id, `eq.${leaseUntil}`, {
        notion_next_attempt_at: null,
        notion_page_url: page.url,
        notion_error: null,
      })
    } catch (error) {
      const message = error instanceof Error ? error.message : "Notion delivery failed"
      console.error(`Notion delivery for ${note.id}: ${message}`)
      await update(note.id, `eq.${leaseUntil}`, {
        notion_next_attempt_at: new Date(Date.now() + 30_000).toISOString(),
        notion_error: message,
      })
    }
  }
}

export function deliverNotionInBackground(
  endpoint: string,
  headers: HeadersInit,
  settings: NotionSettings | null,
  openaiKey: string,
) {
  if (!settings) return
  const delivery = deliverPendingNotes(endpoint, headers, settings, openaiKey).catch((error) => {
    console.error(error instanceof Error ? error.message : "Notion delivery failed")
  })
  if (typeof EdgeRuntime !== "undefined") EdgeRuntime.waitUntil(delivery)
}
