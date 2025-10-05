#include <iostream>
#include <vector>
#include <string>
#include <sstream>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <algorithm>

using namespace std;

// --- Global History and Helper Function ---
vector<string> history_list;

// Function to convert vector of strings to C-style array of char* for execvp
char** to_c_args(const vector<string>& args) {
    char** c_args = new char*[args.size() + 1];
    for (size_t i = 0; i < args.size(); ++i) {
        c_args[i] = new char[args[i].length() + 1];
        strcpy(c_args[i], args[i].c_str());
    }
    c_args[args.size()] = nullptr;
    return c_args;
}

// Function to clean up memory allocated by to_c_args
void free_c_args(char** c_args) {
    if (!c_args) return;
    for (int i = 0; c_args[i] != nullptr; ++i) {
        delete[] c_args[i];
    }
    delete[] c_args;
}

// --- Built-in Commands ---

bool handle_cd(const vector<string>& args) {
    if (args[0] == "cd") {
        const char* path = (args.size() > 1) ? args[1].c_str() : getenv("HOME");
        if (chdir(path) != 0) {
            perror("cd");
        }
        return true;
    }
    return false;
}

bool handle_history(const vector<string>& args) {
    if (args[0] == "history") {
        for (size_t i = 0; i < history_list.size(); ++i) {
            cout << i + 1 << "\t" << history_list[i] << endl;
        }
        return true;
    }
    return false;
}

bool handle_builtins(const vector<string>& args) {
    if (args.empty()) return true;
    if (args[0] == "exit") {
        cout << "Exiting myshell. Goodbye." << endl;
        history_list.clear(); 
        exit(0);
    }
    return handle_cd(args) || handle_history(args);
}

// --- CORRECTED I/O Redirection Handling ---

bool apply_redirection(const vector<string>& args, vector<string>& clean_args) {
    clean_args.clear();
    int fd = -1; // Initialize fd to a safe, invalid value (Fixes the uninitialized warning)
    
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == ">" || args[i] == ">>" || args[i] == "<") {
            // Found a redirection operator
            if (i + 1 >= args.size()) {
                cerr << "myshell: Redirection syntax error: missing file name." << endl;
                return false;
            }
            
            string filename = args[i + 1];
            
            // 1. Assign correct open flags and redirect STDIN/STDOUT
            if (args[i] == ">") {
                // Truncate or create
                fd = open(filename.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (fd >= 0) dup2(fd, STDOUT_FILENO);
            } else if (args[i] == ">>") {
                // Append or create
                fd = open(filename.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
                if (fd >= 0) dup2(fd, STDOUT_FILENO);
            } else if (args[i] == "<") {
                // Redirect standard input from the file
                fd = open(filename.c_str(), O_RDONLY);
                if (fd >= 0) dup2(fd, STDIN_FILENO);
            }

            // 2. Critical Error Check
            if (fd < 0) {
                // Open failed for the attempted redirection
                perror("myshell: open/redirection failed");
                return false;
            }
            
            close(fd); // File descriptor is now copied to STDIN/STDOUT, so close the original
            i++; // Skip the filename
        } else {
            // Keep the argument if it's not a redirection operator/filename
            clean_args.push_back(args[i]);
        }
    }
    return true;
}


// --- Pipe Execution (Final Robust Fix) ---
void execute_piped_commands(vector<string>& cmd1, vector<string>& cmd2) {
    int pfd[2];
    pid_t pid1, pid2;

    if (pipe(pfd) == -1) {
        perror("pipe");
        return;
    }

    // 1. Fork the first command (WRITER)
    pid1 = fork();
    if (pid1 == 0) {
        // CHILD 1: WRITER
        close(pfd[0]); // Close read end
        
        // Redirect standard output
        if (dup2(pfd[1], STDOUT_FILENO) == -1) {
            perror("dup2 writer");
            close(pfd[1]);
            _exit(EXIT_FAILURE);
        }
        close(pfd[1]); // Close the pipe write descriptor after dup2()

        char** c_args = to_c_args(cmd1);
        execvp(c_args[0], c_args);
        
        perror("execvp cmd1");
        free_c_args(c_args);
        _exit(EXIT_FAILURE);
    } 

    // 2. Fork the second command (READER)
    pid2 = fork();
    if (pid2 == 0) {
        // CHILD 2: READER
        close(pfd[1]); // Close write end
        
        // Redirect standard input
        if (dup2(pfd[0], STDIN_FILENO) == -1) {
            perror("dup2 reader");
            close(pfd[0]);
            _exit(EXIT_FAILURE);
        }
        close(pfd[0]); // Close the pipe read descriptor after dup2()

        char** c_args = to_c_args(cmd2);
        execvp(c_args[0], c_args);
        
        perror("execvp cmd2");
        free_c_args(c_args);
        _exit(EXIT_FAILURE);
    } 

    // 3. PARENT PROCESS: Close both pipe ends
    // THIS IS ABSOLUTELY ESSENTIAL!
    close(pfd[0]);
    close(pfd[1]);

    // 4. Wait for both children to finish
    waitpid(pid1, NULL, 0);
    waitpid(pid2, NULL, 0);
}

// --- Main Execution Logic ---

void execute_external_command(const vector<string>& args, bool is_background) {
    vector<string> clean_args;

    // Preserve current STDIN/STDOUT file descriptors for restoration
    int saved_stdin = dup(STDIN_FILENO);
    int saved_stdout = dup(STDOUT_FILENO);

    if (!apply_redirection(args, clean_args)) {
        // Redirection failed, restore descriptors
        dup2(saved_stdin, STDIN_FILENO);
        dup2(saved_stdout, STDOUT_FILENO);
        close(saved_stdin);
        close(saved_stdout);
        return;
    }
    
    if (clean_args.empty()) {
        dup2(saved_stdin, STDIN_FILENO);
        dup2(saved_stdout, STDOUT_FILENO);
        close(saved_stdin);
        close(saved_stdout);
        return;
    }

    pid_t pid = fork();

    if (pid == 0) {
        // CHILD PROCESS
        char** c_args = to_c_args(clean_args);
        
        execvp(c_args[0], c_args);
        
        // If execvp returns, it failed
        perror("execvp");
        free_c_args(c_args);
        _exit(EXIT_FAILURE); // Use _exit for safety in child process
    } else if (pid > 0) {
        // PARENT PROCESS
        if (!is_background) {
            // Wait for foreground command
            waitpid(pid, NULL, 0);
        } else {
            // Background command
            cout << "[" << pid << "] started in background" << endl;
        }
    } else {
        perror("fork");
    }

    // Restore original file descriptors
    dup2(saved_stdin, STDIN_FILENO);
    dup2(saved_stdout, STDOUT_FILENO);
    close(saved_stdin);
    close(saved_stdout);
}

// --- Tokenizer and Dispatcher ---

void parse_and_execute(string& line) {
    if (line.empty()) return;

    // Check for piping first
    size_t pipe_pos = line.find('|');
    if (pipe_pos != string::npos) {
        // Handle Pipe Logic
        string cmd1_str = line.substr(0, pipe_pos);
        string cmd2_str = line.substr(pipe_pos + 1);

        // Simple tokenization for piped commands
        vector<string> cmd1_args, cmd2_args;
        stringstream ss1(cmd1_str);
        string token;
        while (ss1 >> token) {
            cmd1_args.push_back(token);
        }
        stringstream ss2(cmd2_str);
        while (ss2 >> token) {
            cmd2_args.push_back(token);
        }

        if (!cmd1_args.empty() && !cmd2_args.empty()) {
            execute_piped_commands(cmd1_args, cmd2_args);
        } else {
            cerr << "myshell: Invalid pipe syntax." << endl;
        }
        return;
    }

    // Standard tokenization for single commands and redirection
    vector<string> tokens;
    stringstream ss(line);
    string token;
    bool is_background = false;

    while (ss >> token) {
        tokens.push_back(token);
    }
    
    if (tokens.empty()) return;

    // Check for background operator
    if (tokens.back() == "&") {
        is_background = true;
        tokens.pop_back(); // Remove '&' from command arguments
    }
    
    // Check built-ins first
    if (handle_builtins(tokens)) {
        return;
    }

    // Execute external command with redirection/background handling
    execute_external_command(tokens, is_background);
}


// --- Main Shell Loop ---

int main() {
    string line;

    // Set up signal handling to avoid crashing on Ctrl+C (optional but recommended)
    signal(SIGINT, SIG_IGN); 
    
    while (true) {
        // Display current directory in prompt
        char cwd[1024];
        if (getcwd(cwd, sizeof(cwd)) == nullptr) {
            perror("getcwd");
            strcpy(cwd, "unknown");
        }
        
        // Print the prompt: myshell:/home/user/myprojectwork$
        cout << "myshell:" << cwd << "$ ";
        cout.flush(); // Ensure prompt is displayed immediately

        // Read user input
        if (!getline(cin, line)) {
            // Handle Ctrl+D (EOF)
            cout << "\nExiting myshell. Goodbye." << endl;
            break;
        }

        // Add command to history
        if (!line.empty()) {
            // Only add if not history command itself
            if (line.find("history") == string::npos) {
                history_list.push_back(line);
            }
        }

        // Execute command
        parse_and_execute(line);

        // Clean up terminated background processes (Reap zombies)
        while (waitpid(-1, NULL, WNOHANG) > 0); 
    }

    history_list.clear();
    return 0;
}
