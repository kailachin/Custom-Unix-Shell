#include <iostream>
#include <vector>
#include <string>
#include <sstream>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>

using namespace std;

static vector<string> history_cmds;

// Read a line from stdin (wrapper)
string readInput() {
    string line;
    if (!getline(cin, line)) return string(); // EOF -> empty
    return line;
}

// Tokenize a segment using stringstream (no advanced quote handling)
vector<string> tokenize(const string &segment) {
    vector<string> tokens;
    string tok;
    stringstream ss(segment);
    while (ss >> tok) tokens.push_back(tok);
    return tokens;
}

// Parse one command segment: fill args and optional redirection files
void parseCommand(const string &segment, vector<string> &args,
                  string &input_file, string &output_file) {
    args.clear();
    input_file.clear();
    output_file.clear();

    vector<string> toks = tokenize(segment);
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i] == "<") {
            if (i + 1 < toks.size()) { input_file = toks[i+1]; ++i; }
        } else if (toks[i] == ">") {
            if (i + 1 < toks.size()) { output_file = toks[i+1]; ++i; }
        } else {
            args.push_back(toks[i]);
        }
    }
}

// Convert vector<string> -> vector<char*> for execvp
vector<char*> make_cargv(const vector<string> &args) {
    vector<char*> argv;
    for (const auto &s : args) argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);
    return argv;
}

// Builtins: return true if handled (should be run in parent)
bool handleBuiltin(const vector<string> &args) {
    if (args.empty()) return true;

    string cmd = args[0];
    if (cmd == "exit") {
        exit(0);
    } else if (cmd == "cd") {
        const char *path = nullptr;
        if (args.size() >= 2) path = args[1].c_str();
        else path = getenv("HOME");
        if (!path || chdir(path) != 0) perror("cd");
        return true;
    } else if (cmd == "help") {
        cout << "Help: builtins: cd [dir], exit, help, history\n";
        cout << "Supports external commands, single pipe '|', and '<' , '>' redirection.\n";
        return true;
    } else if (cmd == "history") {
        for (size_t i = 0; i < history_cmds.size(); ++i)
            cout << i+1 << "  " << history_cmds[i] << "\n";
        return true;
    }
    return false;
}

// Setup file redirections in child process; returns false on failure
bool applyRedirection(const string &infile, const string &outfile) {
    if (!infile.empty()) {
        int fd = open(infile.c_str(), O_RDONLY);
        if (fd < 0) { perror(("open " + infile).c_str()); return false; }
        if (dup2(fd, STDIN_FILENO) < 0) { perror("dup2 input"); close(fd); return false; }
        close(fd);
    }
    if (!outfile.empty()) {
        int fd = open(outfile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) { perror(("open " + outfile).c_str()); return false; }
        if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2 output"); close(fd); return false; }
        close(fd);
    }
    return true;
}

// Execute a single command (no pipe) in child and wait in parent
void executeSingle(const vector<string> &args,
                   const string &infile, const string &outfile) {
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return; }
    if (pid == 0) {
        // Child
        if (!applyRedirection(infile, outfile)) exit(EXIT_FAILURE);
        auto argv = make_cargv(args);
        execvp(argv[0], argv.data());
        perror("execvp");
        exit(EXIT_FAILURE);
    } else {
        // Parent
        int status;
        waitpid(pid, &status, 0);
    }
}

// Execute two commands connected by a single pipe: left | right
void executePipe(const vector<string> &left_args, const string &left_in, const string &left_out,
                 const vector<string> &right_args, const string &right_in, const string &right_out) {
    int pipefd[2];
    if (pipe(pipefd) < 0) { perror("pipe"); return; }

    pid_t left_pid = fork();
    if (left_pid < 0) { perror("fork"); close(pipefd[0]); close(pipefd[1]); return; }

    if (left_pid == 0) {
        // Left child: stdout -> pipe write
        close(pipefd[0]); // close read end
        if (!left_in.empty()) {
            if (!applyRedirection(left_in, "")) exit(EXIT_FAILURE);
        }
        // if left_out specified, it overrides pipe (rare); implement: if left_out not empty, send to file
        if (!left_out.empty()) {
            if (!applyRedirection("", left_out)) exit(EXIT_FAILURE);
        } else {
            if (dup2(pipefd[1], STDOUT_FILENO) < 0) { perror("dup2 left"); exit(EXIT_FAILURE); }
        }
        close(pipefd[1]);
        auto argv = make_cargv(left_args);
        execvp(argv[0], argv.data());
        perror("execvp (left)");
        exit(EXIT_FAILURE);
    }

    pid_t right_pid = fork();
    if (right_pid < 0) { perror("fork"); return; }

    if (right_pid == 0) {
        // Right child: stdin <- pipe read
        close(pipefd[1]); // close write end
        if (!right_out.empty()) {
            if (!applyRedirection("", right_out)) exit(EXIT_FAILURE);
        }
        if (!right_in.empty()) {
            // If right has an explicit input file, it overrides the pipe
            if (!applyRedirection(right_in, "")) exit(EXIT_FAILURE);
        } else {
            if (dup2(pipefd[0], STDIN_FILENO) < 0) { perror("dup2 right"); exit(EXIT_FAILURE); }
        }
        close(pipefd[0]);
        auto argv = make_cargv(right_args);
        execvp(argv[0], argv.data());
        perror("execvp (right)");
        exit(EXIT_FAILURE);
    }

    // Parent
    close(pipefd[0]);
    close(pipefd[1]);

    // Wait both children
    int status;
    waitpid(left_pid, &status, 0);
    waitpid(right_pid, &status, 0);
}

// SIGINT handler: print newline and prompt again
void sigint_handler(int) {
    const char *nl = "\n";
    write(STDOUT_FILENO, nl, strlen(nl));
}

int main() {
    // Install SIGINT handler so Ctrl+C doesn't kill the shell itself
    struct sigaction sa;
    sa.sa_handler = sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGINT, &sa, nullptr);

    while (true) {
        // Prompt
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd)) != nullptr) cout << "mysh:" << cwd << "$ ";
        else cout << "mysh$ ";
        cout.flush();

        string line = readInput();
        if (line.empty()) {
            if (cin.eof()) { cout << "\n"; break; } // Ctrl+D -> exit
            continue;
        }

        // Trim (simple)
        auto start = line.find_first_not_of(" \t\r\n");
        if (start == string::npos) continue;
        auto end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

        if (line.empty()) continue;

        // Save history
        history_cmds.push_back(line);

        // Detect pipe (single)
        size_t pipe_pos = line.find('|');
        if (pipe_pos == string::npos) {
            // Single command
            vector<string> args;
            string infile, outfile;
            parseCommand(line, args, infile, outfile);
            if (args.empty()) continue;

            // Builtin handled in parent
            if (handleBuiltin(args)) continue;

            executeSingle(args, infile, outfile);
        } else {
            // Split into left and right around first '|'
            string left_seg = line.substr(0, pipe_pos);
            string right_seg = line.substr(pipe_pos + 1);

            vector<string> left_args, right_args;
            string left_in, left_out, right_in, right_out;

            parseCommand(left_seg, left_args, left_in, left_out);
            parseCommand(right_seg, right_args, right_in, right_out);

            if (left_args.empty() || right_args.empty()) {
                cerr << "Invalid pipe usage\n";
                continue;
            }

            // If either side is builtin, we handle only allowed builtins in parent.
            // Simpler: do not support executing builtins across pipe — run both as external.
            if ( (left_args.size() && (left_args[0]=="cd" || left_args[0]=="exit" || left_args[0]=="help" || left_args[0]=="history")) ||
                 (right_args.size() && (right_args[0]=="cd" || right_args[0]=="exit" || right_args[0]=="help" || right_args[0]=="history")) ) {
                // We will just print an error for clarity
                cerr << "Piping builtins is not supported.\n";
                continue;
            }

            executePipe(left_args, left_in, left_out, right_args, right_in, right_out);
        }
    }

    return 0;
}




