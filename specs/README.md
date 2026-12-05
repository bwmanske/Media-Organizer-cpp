# Program Specifications

These specifications describe Media Organizer at a level that allows a
port to another platform (Linux/macOS/other UI toolkit) without reading
the Windows source. They define *what* the program does;
`../docs/implementation.md` describes how this particular build does it.

| Spec | Contents |
|---|---|
| [overview.md](overview.md) | Purpose, functional requirements, architecture |
| [configuration.md](configuration.md) | Every configuration key, defaults, secret precedence |
| [data-model.md](data-model.md) | Database schema, statuses, output files, decisions format |
| [core-algorithms.md](core-algorithms.md) | Name parsing, junk rules, duplicate ranking, path safety, title matching |
| [workflows.md](workflows.md) | The seven jobs, their preconditions, effects, and plan tables |
| [integrations.md](integrations.md) | ffprobe, TVDB v4, TMDB v3, OpenAI-compatible LLM contracts and caches |
| [gui.md](gui.md) | Toolkit-independent UI requirements |
| [porting.md](porting.md) | Windows-specific facilities and their portable replacements |
