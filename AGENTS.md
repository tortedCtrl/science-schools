# Agent Instructions

## Project
- See [README.md](README.md) for the project overview and setup instructions.
- The platform explores researcher connections and communities using bibliographic data. Product requirements are documented in [docs/PRD.md](docs/PRD.md).
- Work priorities and milestones are documented in [docs/ROADMAP_45_DAYS.md](docs/ROADMAP_45_DAYS.md).
- The backend consists of a C++ API and computation module; the frontend uses React and TypeScript.
- Algorithmic communities are analytical hypotheses, not confirmed scientific schools. Do not add researcher competence ratings or draw conclusions about individual migration.

## Code Search
- Use Graphify and the existing `graphify-out/graph.json` first when searching the codebase or exploring its architecture and module relationships.
- Main commands: `graphify query "question"`, `graphify explain "symbol"`, and `graphify path "symbol A" "symbol B"`.
- If the graph is missing or outdated, use the `graphify` skill to build or update it.
- Verify findings against source files: graph relationships may be incomplete or inferred. Use `rg` for exact text searches and when Graphify is unavailable or cannot find the relevant code.

## Working with Code
- Before editing files, follow the applicable `AGENTS.md` instructions in their subdirectories.
- Preserve the existing code style unless explicitly asked to change it. Follow local conventions and current best practices for the stack.
- Limit changes to the minimum necessary files and preserve existing behavior.
- Do not store secrets in code or expose them in logs.
- Before finishing, run the checks relevant to the change and fix any errors introduced by your changes.
