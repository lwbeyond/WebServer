---
description: "Project guardrails for agents working on WebServer"
---

# AGENTS.md

## Goals
- Keep a clear boundary between Net, HTTP, App, and Infra layers.
- Prioritize C++20, simple dependencies, and RAII safety.
- Prefer incremental refactors that preserve behavior and testability.

## Scope and Boundaries
- Net layer: event loop, epoll, timers, connection lifecycle.
- HTTP layer: parsing, routing, response building.
- App layer: Mini OJ business logic only.
- Infra layer: MySQL pool, Docker pool, logging, config.

## Do
- Keep API routes under /api/* and static assets under /resources.
- Add new functionality via App layer services and Router handlers.
- Use CMake as the primary build system; keep Makefile minimal.
- Update docs when behavior or architecture changes.

## Do Not
- Do not put business logic inside connection or parser classes.
- Do not introduce heavy external dependencies.
- Do not add audio/video features or load-test tooling.
- Do not write to build/ (CMake output) or edit generated files.

## Coding Conventions
- C++20, avoid raw ownership; prefer smart pointers and RAII.
- Keep classes small and single-purpose.
- Log only meaningful events (avoid noisy per-request logs).

## Testing
- Provide local repro steps when adding endpoints.
- Prefer small CLI clients or unit tests over load testing.
