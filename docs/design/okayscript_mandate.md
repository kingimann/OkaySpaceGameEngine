# OkayScript as a general-purpose language: the owner's request (2026-12-12)

Internal record. The owner's request, verbatim, followed by the owner's clarifications. Every session working on OkayScript
works from this page; the audit, the capability tracker and the roadmap that answer it are in
[okayscript_capabilities.md](okayscript_capabilities.md) (the one capability tracker), with the language-feature detail in
[okayscript/LANGUAGE_COMPLETENESS.md](../../okayscript/LANGUAGE_COMPLETENESS.md), the web part in
[okayscript_web.md](okayscript_web.md) and the domain audit in [okayscript_domains.md](okayscript_domains.md).

## Clarifications from the owner (they override the request where they differ)

- 2026-12-12: "cryptography you can use third party to add", then "third party only for crpyto". Third-party libraries are
  allowed for cryptography and TLS only (libsodium, the platform's TLS). Everything else the request lists is written by us
  (CLAUDE.md rule 19a): database protocols and file formats, compression, archives, images, audio, PDF, email, machine-learning
  model formats and inference, GPU computing, and so on. "Use external libraries where necessary" in section 17 therefore means
  cryptography only; the platforms' own SDKs remain build tools and system APIs as rules 24b to 24e allow.
- 2026-12-12: "Use OkayScript for all backend systems and game logic. If OkayScript does not currently support browser
  execution, use TypeScript, HTML and CSS for the frontend." (CLAUDE.md rule 5c.)
- 2026-12-12: "just focus on expanding okayscript for now", "full force on okayscript".

## The request

I want to expand OkayScript into a complete, standalone, general-purpose programming language capable of building virtually any type of software.
OkayScript must not be limited to OkayEngine or game development.
Before implementing anything, audit the existing compiler, runtime, standard library, module system, compilation targets, package management, tooling and documentation.
Identify what is complete, incomplete, missing or requires architectural improvements. Reuse existing functionality instead of duplicating it.

### 1. Web development
Enable developers to build complete websites and web applications using OkayScript.
Implement or expand: WebAssembly compilation. JavaScript interoperability. Browser API bindings. DOM manipulation. Reactive user interfaces. Reusable UI components. HTML and CSS generation. Client-side and server-side routing. Server-side rendering. Forms and validation. Browser storage. HTTP clients and servers. REST APIs. WebSockets. Sessions and cookies. Authentication and authorization. File uploads and downloads. Web development server. Hot reload. Production web application packaging.
The long-term goal is to allow developers to build both frontend and backend applications primarily using OkayScript.

### 2. Desktop application development
Support native desktop applications on Windows, Linux and macOS.
Provide reusable libraries for: Windows and application management. Buttons, text fields, menus and other UI controls. Responsive layouts. File and folder dialogs. Notifications. System tray applications. Clipboard access. Drag and drop. Printing. Accessibility. Multiple windows. Hardware-accelerated graphics. Native operating system integration. Application packaging and installers. Automatic application updates.
Developers should be able to create desktop applications without requiring OkayEngine.

### 3. Mobile application development
Support Android and iOS application development.
Include: Native application compilation and packaging. Touch and gesture handling. Responsive mobile interfaces. Camera access. Microphone access. Device sensors. GPS and location services. Notifications. Local storage. Secure credential storage. Background tasks. Application permissions. Platform lifecycle management. Native Android and iOS API interoperability. App signing and deployment tooling.
Respect platform SDK, signing and distribution requirements.

### 4. Game development
Expand OkayScript's capabilities for both standalone games and games developed inside OkayEngine.
Support: 2D and 3D rendering. Audio. Physics. Animation. Input and controller handling. Multiplayer networking. Dedicated servers. Entity management. Artificial intelligence and pathfinding. Procedural generation. Save systems. Asset management. Virtual and augmented reality where supported. Cross-platform game compilation.
Keep OkayEngine-specific APIs separate from general-purpose OkayScript libraries.

### 5. Backend and server development
Allow developers to build production-ready backend services.
Include: HTTP and HTTPS servers. Asynchronous networking. TCP and UDP communication. WebSockets. API development. Middleware. Database connection pooling. Background workers. Scheduled tasks. Message queues. Distributed services. Interprocess communication. Caching. Load balancing support. Logging and monitoring. Rate limiting. Secure authentication. Graceful shutdown. Server configuration. Container deployment.

### 6. Database development
Provide a consistent database interface supporting: SQLite. PostgreSQL. MySQL and MariaDB. Microsoft SQL Server. Redis. Document databases. Geospatial databases.
Include prepared statements, transactions, migrations, connection pooling, query builders, serialization and safe parameter handling.
Make common database operations simple without preventing developers from executing advanced queries.

### 7. Systems programming
Expand OkayScript so it can build low-level and performance-critical software.
Support: Manual and automatic memory management. Custom allocators. Pointers and memory-safe abstractions. SIMD. Multithreading. Atomic operations. Shared memory. Dynamic and static library creation. Foreign function interfaces. C-compatible ABI. Hardware communication. Serial ports. Operating system APIs. Embedded systems. Freestanding compilation. Operating system and kernel development. Cross-compilation.
Provide safe defaults while allowing explicit low-level control when necessary.

### 8. Automation and command-line tools
Enable developers to build: Command-line applications. Build systems. File management tools. System administration tools. Task automation. Data processing pipelines. Backup utilities. Network utilities. Development tools. Interactive terminal applications.
Provide simple APIs for common automation tasks.

### 9. Artificial intelligence and scientific computing
Provide optional libraries for: Matrix and vector operations. Statistics. Numerical computing. Data analysis. Machine learning. Neural networks. Model inference. GPU computing. Image processing. Audio processing. Computer vision. Scientific simulations. Data visualization.
Support interoperability with established model formats and external computing libraries where necessary.

### 10. Comprehensive standard library
Expand the standard library and optional modules to cover common programming requirements.
Include: Mathematics. Collections. Strings and text processing. Regular expressions. Dates, times and time zones. File systems. Networking. JSON, XML, CSV and other common formats. Compression. Archives. Cryptography using vetted implementations. Unicode. Localization. Configuration. Error handling. Logging. Testing. Random number generation. Image manipulation. Audio manipulation. PDF and document generation. Email protocols. Geographical calculations. Concurrency. Process management.
Avoid putting every specialized feature directly into the language core. Use a well-organized module system to prevent naming conflicts, unnecessary dependencies and bloated executables.

### 11. Developer experience
OkayScript should prioritize simplicity and productivity.
I want developers to accomplish in 50 lines of OkayScript what might require 100 lines in another language, without sacrificing functionality, performance, maintainability or type safety.
Develop: Package manager. Dependency management. Project templates. Project scaffolding. Build system. Code formatter. Linter. Debugger. Profiler. Language Server Protocol support. IDE integration. Autocomplete. Syntax highlighting. Automatic documentation generation. Interactive REPL. Helpful compiler diagnostics. Automated testing framework. Benchmarking framework. Cross-platform SDK management.
Common tasks should require minimal boilerplate.
Developers should not have to repeatedly implement functionality that could reasonably be provided by reusable OkayScript libraries.

### 12. Unified development workflow
Establish a consistent development workflow across all application types.
Provide project templates and commands for creating, running, testing, building and publishing: Websites. Web applications. Desktop applications. Mobile applications. Games. Dedicated servers. Command-line tools. Libraries. Embedded applications. System software.
Use consistent conventions across platforms while allowing access to platform-specific functionality.

### 13. Performance and compilation
Continue improving OkayScript's compiler and runtime.
Support appropriate compilation and execution modes, including: Native ahead-of-time compilation. Just-in-time compilation. Bytecode execution. WebAssembly. Cross-compilation. Debug and release builds. Link-time optimization. Dead code elimination. Incremental compilation. Profile-guided optimization where practical. Tree shaking for web applications.
Benchmark against established languages using equivalent implementations, compiler settings and workloads.
Do not sacrifice correctness or safety to achieve misleading benchmark results.

### 14. Interoperability
OkayScript should be capable of communicating with existing software ecosystems.
Provide interoperability where practical with: C and C++. Rust through compatible interfaces. JavaScript. Python. Java and Kotlin. Swift and Objective-C. Native operating system libraries. Existing shared libraries. REST APIs. Standard binary and data formats.
The goal is to reduce dependency on other programming languages, not prevent developers from accessing existing technologies.

### 15. Documentation and learning
Expand the existing GitHub Wiki into comprehensive language documentation.
Include: Beginner tutorials. Language syntax reference. Standard library reference. Module documentation. Web development tutorials. Desktop application tutorials. Mobile application tutorials. Game development tutorials. Backend development tutorials. Systems programming tutorials. Complete example projects. Performance guidelines. Security guidelines. Migration guides. Platform compatibility tables.
Every public library must have documentation, working examples and automated tests.

### 16. Validation through real applications
Do not consider a development category complete simply because its APIs exist.
Build working reference applications, including: A complete website. A full-stack web application. A desktop text editor. An Android application. An iOS application. A multiplayer game. A database-backed REST API. A dedicated multiplayer server. A command-line utility. A data analysis application. A low-level systems application.
These applications must compile, run and perform their intended functions.
Use these applications to identify missing functionality, compiler defects, performance problems and usability issues.

### 17. Implementation rules
- Audit before implementing.
- Preserve existing working functionality.
- Do not duplicate existing systems.
- Do not introduce unnecessary syntax or breaking changes.
- Do not create empty APIs, stubs or placeholder implementations and mark them complete.
- Do not silently substitute another programming language for missing OkayScript functionality.
- Use external libraries where necessary, with properly documented bindings and licensing. (Clarified: cryptography only.)
- Avoid unnecessary third-party dependencies.
- Do not reinvent security-sensitive algorithms unnecessarily.
- Keep specialized functionality modular.
- Ensure new functionality works with the actual compiler and runtime.
- Test all supported platforms where the necessary hardware and SDKs are available.
- Clearly report anything that cannot be tested.
- Maintain a centralized capability tracker.
- Update the GitHub Wiki continuously.
- Submit manageable, independently tested pull requests.

For every capability, track: Not implemented. Partially implemented. Implemented but untested. Tested and functional. Production-ready.

### Final objective
I want OkayScript to become an independent programming ecosystem capable of building websites, mobile applications, desktop software, games, servers, automation tools, scientific applications and low-level systems software.
OkayEngine should become one of many products that can be built using OkayScript, rather than the only reason OkayScript exists.
Begin with a comprehensive repository audit, establish a dependency-aware implementation roadmap, and proceed with development in manageable phases.
Prioritize foundational capabilities that unlock multiple application categories before developing specialized features.
Do not stop after producing the roadmap. Begin implementing the missing foundations, test them, document them and continue through the roadmap.
