# Skills

Working notes for an agent (or a person) who uses reCK2 from the outside: how a host takes it in, how its script
libraries are made, what each tool is for, and the traps. Each folder holds one `SKILL.md`.

| Skill | Read it when |
|---|---|
| [reck2-host-integration](reck2-host-integration/SKILL.md) | you put reCK2 into a program that runs the game (a server, a TAS tool, a client) |
| [reck2-script-libraries](reck2-script-libraries/SKILL.md) | you make, ship or debug compiled script libraries, or wonder why a script runs interpreted |
| [reck2-stencil-tables](reck2-stencil-tables/SKILL.md) | you remake the JIT's tables, or bring the JIT to a new system or CPU |
| [reck2-tools](reck2-tools/SKILL.md) | you need one of the small programs in `tools/` |
| [reck2-pitfalls](reck2-pitfalls/SKILL.md) | before you change the engine, its inputs or a host, and when a check fails for no visible reason |

They describe the repository as it is; the specifications are in `docs/spec`, the reasons in `docs/impl` and
`docs/notes`. Where a skill and the source disagree, the source is right: fix the skill.
