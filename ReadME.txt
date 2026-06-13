1. Headers and Global Structures
The file includes standard C++ and POSIX headers needed for: input/output (iostream), string and vector management, tokenization via stringstream,system calls (fork, execvp, waitpid), file operations (open, dup2), signal handling (signal.h)
A history_cmds vector is declared globally to store user command history.
2. Reading User Input
readInput() uses getline() to read a full line from stdin.
 If it encounters EOF (such as Ctrl+D), it returns an empty string so the shell can exit cleanly.
3. Tokenizing Input
The function tokenize() splits a command string into individual tokens using whitespace as a delimiter.
 The tokenizer is simple on purpose and does not handle advanced features like quotation marks or escaped spaces.
Example:
 ls -l /home → ["ls", "-l", "/home"]

4. Parsing Commands and Detecting Redirection
parseCommand() processes a command segment and extracts: Program name + arguments, Optional input file (< filename), Optional output file (> filename)
The function removes redirection symbols from the argument list so only valid program arguments are passed to execvp().
5. Preparing Arguments for execvp()
make_cargv() converts vector<string> into a vector<char*> suitable for execvp().
 A null pointer is appended at the end as required by POSIX.
6. Built-In Commands
handleBuiltin() recognizes and executes built-in commands inside the parent process, without forking:
Supported built-ins: exit — exits the shell, cd — changes the working directory, help — prints supported commands, history — prints previously entered commands
If a built-in is executed, the function returns true, signaling the caller that no external process should be launched.
7. Applying Input/Output Redirection
applyRedirection() runs in the child process. It handles:
< infile → replacing STDIN with the file
> outfile → replacing STDOUT with the file
It uses open(), dup2(), and close() to safely replace file descriptors.
If any step fails, the child prints an error and exits.
8. Executing a Single External Command
executeSingle() launches external programs using the standard fork/exec pattern:
Parent calls fork()


Child:
performs any redirection
calls execvp() to replace itself with the external program


Parent:
waits for the child using waitpid()
This allows the shell to run normal Linux commands like ls, grep, or cat.
9. Beginning of Pipeline Execution
The next function, executePipe(), begins with:
int pipefd[2];
This allocates file descriptors used for a Unix pipe, which will later link the output of one command to the input of another (e.g., ls | grep txt).
 The detailed pipeline logic continues beyond this point and is explained in the following section of the README (outside of this portion). 
ExecutePipe() implements execution of: left_command and right_command. It supports optional redirection on either side and uses one Unix pipe to connect the two commands. This shell does not support piping built-in commands.
Creates a pipe with pipefd[2] where,
Pipefd[0] = read end
Pipefd[1] = write end
If the creation of the pipe fails, print an error
EX: mysh$ ls | grep .cpp
The left child process is created via fork(). It is responsible for:
Close read end of pipe
Apply input redirection (left_in) if provided
Apply output redirection (left_out) if provided (overrides the pipe)
Converts arguments and then executes the program
The right child process does the same. It is created by the second fork() and closes the pipe write end, applies the right_out or right_in, and then converts arguments and executes.
The parent process waits for both children using waitpid() calls. The pipeline requires two separate child processes because both commands run concurrently with one writing into the pipe and the other reading from it.
EX: mysh$ cat data.txt | wc -l
The left child writes to pipe, the right child reads from pipe, and the parent waits until both children are done.
10. Sigint Handling
This interrupt handler prevents ctrl+c from terminating the shell while it prints a newline and redisplays the prompt.
Installed using sigaction() with SA_RESTART
11. Main Shell Loop
This provides the interactive shell. It first displays: mysh: <current-working-directory>$
In the main, inputs are read through readInput(), trims whitespace, and ignores empty commands.
History: All valid commands are also added to history_cmds
Pipe Detection:
If the command contains |, it is split into left and right segments and parsed independently 
Run using executePipe()
If there is no pipe, the command is parsed and the builtins are handled before it is run via executeSingle().
EX:
mysh:/home$ ls -l | grep .txt
notes.txt
mysh:/home$ 
The loop continues until exit builtin or EOF.
