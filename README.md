# CS 374 Course Portfolio Project
Operating Systems I, Oregon State University, Spring 2026\
\
Project Title: SMALLSH\
Implementation: C\
\
This program is a shell implementation that includes a subset of features found in common shells, such as bash, including:
- a command-line prompt
- the built-in commands `exit`, `cd`, and `status`
- support for command execution by creating new processes using the `exec()` family of functions
- support for input and output redirection
- support for foreground and background process execution
- custom handler implementation for `SIGINT` and `SIGTSTP`
