; A raw string whose text looks like the start of GLSL (a layout qualifier or
; the entry point) is handed to the editor's GLSL grammar. The captured text
; includes the """ delimiters; Neovim can trim them with #offset!.
((raw_string_literal) @injection.content
 (#match? @injection.content "[^a-z_]layout *[(]|void +main *[(]")
 (#set! injection.language "glsl"))
