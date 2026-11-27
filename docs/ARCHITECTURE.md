# SpaceTime code architecture

The current architecture reference is the HTML guide:

**[Open the SpaceTime Code Architecture guide](architecture.html)**

It contains the build dependency map, runtime communication model, registered module inventory, object hierarchy, selected state transitions, and source-file index. The static diagrams and tables are part of the page. Its interactive layered class map loads Vis Network v10.1.5 from a pinned CDN release; the rest of the guide remains readable if the library is unavailable.

This HTML is the human-readable architecture reference. For behavior details, consult the current source and tests first, then the implementation-specific references linked in the guide. The build dependency graph is currently curated from the repository's Make/CMake files, manifests, and source; it is not yet emitted by a reverse-graph tool.
