#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_LINE_LEN 2048                               // maximum command line length
#define MAX_NUM_ARGS 512                                // maximum command line arguments
#define BG_REDIRECT "/dev/null"                         // background process I/O redirect
#define BG_PROCESSES 100                                // size of background process array

// Program Name: smallsh.c
// Author: Kristin Christensen
// This program implements a subset of common shell features. It supports three built-in
// commands -- exit, status, and cd -- and uses fork() and exec() functions to handle all 
// other commands. It supports input and output redirection and runs commands as either 
// foreground or background process as specified by the user.


/* Global Variables*/
struct command_line {
    char *argv[MAX_NUM_ARGS + 1];
    int argc;
    char *input_file;
    char *output_file;
    bool is_bg;
};
bool runProgram = true;                                 // keep shell running until exit command received
bool disableBGProcess = false;                          // background processes enabled
pid_t bgPids[BG_PROCESSES] = {0};                       // array to track incomplete background process pids
int lastFGProcess = 0;                                  // termination status of last foreground process run


/* Function Declarations */
struct command_line *parseCommandLine(void);
void changeDir(struct command_line *currCommand);
void displayStatus(void);
void exitProgram(struct command_line *currCommand);
int redirectIO(char *fileName, int fileType, char *type);
void addBgProcess(pid_t pid);
void checkBgProcesses(void);
void handleSIGTSTP(int sigNum);
void runCommand(struct command_line *currCommand, struct sigaction SIGINT_action, struct sigaction SIGTSTP_action);
void freeCommandLine(struct command_line *currCommand);


int main(void) {
    struct sigaction SIGINT_action = {0}, SIGTSTP_action = {0};     // signal handling structs
    
    /*
    The following code to populate sigaction structs and register signal handlers is adapted from
    Module 7 - Exploration: Signal Handling API
    */
    // Populate sigaction structs
    SIGINT_action.sa_handler = SIG_IGN;                             
    sigfillset(&SIGINT_action.sa_mask);
    SIGINT_action.sa_flags = 0;

    SIGTSTP_action.sa_handler = handleSIGTSTP;
    sigfillset(&SIGTSTP_action.sa_mask);
    SIGTSTP_action.sa_flags = SA_RESTART;

    // Register signal handlers
    sigaction(SIGINT, &SIGINT_action, NULL);                            // shell ignores SIGINT
    sigaction(SIGTSTP, &SIGTSTP_action, NULL);

    while (runProgram) {
        struct command_line *currCommand = {0};                         // struct for parsed command line
        currCommand = parseCommandLine();

        if (strcmp(currCommand->argv[0], "cd") == 0) {                  // built-in cd command
            changeDir(currCommand);
        } else if (strcmp(currCommand->argv[0], "status") == 0) {       // built-in status command
            displayStatus();
        } else if (strcmp(currCommand->argv[0], "exit") == 0) {         // built-in exit command
            exitProgram(currCommand);
        } else {                                                        // all other commands
            runCommand(currCommand, SIGINT_action, SIGTSTP_action);
        }
        // Check background processes before returning to shell prompt
        checkBgProcesses();
        // Free allocated memory
        freeCommandLine(currCommand);
    }
    exit(EXIT_SUCCESS);
}


/*
Code for the following function adapted from sample_parser.c provided in the instructions for
Programming Assignment 4: SMALLSH
*/
struct command_line *parseCommandLine(void) {
    // Function to display command line prompt, get command from user, parse the command, and 
    // populate a new command_line structure
    // Returns pointer to a command_line structure

    struct command_line *currCommand = (struct command_line *) calloc(1, sizeof(struct command_line));
    char *str = calloc(MAX_LINE_LEN + 1, sizeof(char));
    bool isValidInput = false;

    // Display command line prompt and get user input
    while (!isValidInput) {
        printf(": ");
        fflush(stdout);
        fgets(str, MAX_LINE_LEN + 1, stdin);
        // Check for comment or blank line
        if (strncmp(str, "#", 1) && strncmp(str, "\n", 1)) {
            isValidInput = true;
        } else {
            checkBgProcesses();                                             // check for termimated bg processes
        }
    }

    // Tokenize the command line string
    char *token = strtok(str, " \n");                                     // handle newline added by fgets
    while (token) {
        if (!strcmp(token, "<")) {                                          // redirect stdin
            currCommand->input_file = strdup(strtok(NULL, " \n"));
        } else if (!strcmp(token, ">")) {                                   // redirect stdout
            currCommand->output_file = strdup(strtok(NULL, " \n"));
        } else if (!strcmp(token, "&")) {                                   // set background process
            currCommand->is_bg = true;
        } else {                                                            // add to arguments array
            currCommand->argv[currCommand->argc++] = strdup(token);
        }
        token = strtok(NULL, " \n");                                        // get next token
    }

    free(str);
    return currCommand;
}

void changeDir(struct command_line *currCommand) {
    // Function to provide built-in change directory functionality in shell
    // Arguments:
    // input: pointer to a command_line structure containing the in-process command
    // Returns 0 if directory change succeeds, otherwise returns -1

    char *pathname = NULL;
    if (currCommand->argv[1] == NULL) {
        pathname = getenv("HOME");
    } else {
        pathname = currCommand->argv[1];
    }

    int result = chdir(pathname);
    if (result == -1) {
        printf("%s: no such file or directory\n", currCommand->argv[1]);
        fflush(stdout);
        exit(EXIT_FAILURE);
    }
}

void displayStatus(void) {
    // Function to provide built-in display status functionality in shell
    // Displays the exit status or terminating signal of the last foreground process

    if (WIFEXITED(lastFGProcess)) {
        printf("exit value %d\n", WEXITSTATUS(lastFGProcess));            // child terminated normally
    } else {
        printf("terminated by signal %d\n", WTERMSIG(lastFGProcess));
    }
    fflush(stdout);
}

void exitProgram(struct command_line *currCommand) {
    // Function to terminate all running background processes upon receipt of "exit" command
    // Arguments:
    // currCommand: pointer to command_line structure

    int childStatus;                                        // process termination status

    runProgram = false;
    // Terminate running processes
    for (int i = 0; i < BG_PROCESSES; i++) {
        if (bgPids[i]) {
            kill(bgPids[i], SIGTERM);
            waitpid(bgPids[i], &childStatus, 0);            // prevent zombie processes
        }
    }
}

int redirectIO(char *fileName, int fileType, char *type) {
    // Function to redirect stdin or stdout to a user-specified file, or to /dev/null for background
    // process with no specified redirect.
    // Arguments:
    // fileName: name of redirect file
    // fileType: 0 for stdin, 1 for stdout
    // type: a string representing either input or output
    // Returns the file descriptor for the redirected file

    int fd;                                                             // file descriptor
    // Open the specified file
    if (fileType == 0) {                                                // redirect stdin
        fd = open(fileName, O_RDONLY);      
    } else {                                                            // redirect stdout           
        fd = open(fileName, O_WRONLY | O_CREAT | O_TRUNC, 0640);
    }
    if (fd == -1) {
        printf("cannot open %s for %s\n", fileName, type);
        fflush(stdout);
        exit(EXIT_FAILURE);
    }
    // Redirect stdin/stdout to new file descriptor
    int result = dup2(fd, fileType);
    if (result == -1) {
        perror("dup2");
        fflush(stdout);
        exit(EXIT_FAILURE);
    }

    return result;
}

void addBgProcess(pid_t pid) {
    // Function to add a new background process pid to tracking array
    // Arguments:
    // pid: the process id of a new forked process

    // Find an open array slot and add the pid
    for (int i = 0; i < BG_PROCESSES; i++) {
        if (bgPids[i] == 0) {
            bgPids[i] = pid;
            // Display informational message
            printf("background pid is %d\n", pid);
            fflush(stdout);
            return;
        }
    }
}

void checkBgProcesses(void) {
    // Function to check the status of open background processes array
    // If background process has terminated, display an informational message

    int processStatus;

    // Check each pid in array
    for (int i = 0; i < BG_PROCESSES; i++) {
        if (bgPids[i] > 0) {                                        // array element contains a pid
            if (waitpid(bgPids[i], &processStatus, WNOHANG) > 0) {  // child process has terminated
                // Get exit status or terminating signal and display message
                if (WIFEXITED(processStatus)) {
                    printf("background pid %d is done: exit value %d\n", bgPids[i], WEXITSTATUS(processStatus));
                } else {
                    printf("background pid %d is done: terminated by signal %d\n", bgPids[i], WTERMSIG(processStatus));
                }
                fflush(stdout);
                bgPids[i] = 0;                          // clear the terminated process pid from array
            }
        }
    }
}

void handleSIGTSTP(int sigNum) {
    // Function to handle receipt of SIGTSTP signal
    // Arguments:
    // sigNum: the signal number that caused handler to be invoked

    char *prompt = ": ";

    // Toggle global indicator variable
    disableBGProcess = !disableBGProcess;
    if (disableBGProcess) {                                         // background processes disabled
        char *beginFGmsg = "\nEntering foreground-only mode (& is now ignored)\n";
        write(STDOUT_FILENO, beginFGmsg, 50);
        fflush(stdout);
        write(STDOUT_FILENO, prompt, 2);
        fflush(stdout);
    } else {                                                        // normal operation restored
        char *endFGmsg = "\nExiting foreground-only mode\n";
        write(STDOUT_FILENO, endFGmsg, 30);
        fflush(stdout);
        write(STDOUT_FILENO, prompt, 2);
        fflush(stdout);
    }
}

void runCommand(struct command_line *currCommand, struct sigaction SIGINT_action, struct sigaction SIGTSTP_action) {
    // Function to run a non-built-in command
    // Arguments:
    // currCommand: pointer to a command_line structure
    // sigact: pointer to a sigaction structure

    int childPid;                                                   // child process pid
    int childStatus;                                                // child termination status

    childPid = fork();
    switch (childPid) {
        case -1:
            perror("fork() failure");
            fflush(stdout);
            exit(EXIT_FAILURE);
            break;
        case 0:
            // Set SIGTSTP disposition to ignore for all child processes
            SIGTSTP_action.sa_handler = SIG_IGN;
            sigfillset(&SIGTSTP_action.sa_mask);
            SIGTSTP_action.sa_flags = 0;
            sigaction(SIGTSTP, &SIGTSTP_action, NULL);
            
            if (!currCommand->is_bg) {
                // Reset SIGINT disposition to default for foreground processes
                SIGINT_action.sa_handler = SIG_DFL;
                sigaction(SIGINT, &SIGINT_action, NULL);
            }

            // Handle I/O redirection prior to exec() call
            if (currCommand->is_bg) {
                // Set background process input/output redirect if not user-specified
                if (!currCommand->input_file) {
                    currCommand->input_file = BG_REDIRECT;
                }
                if (!currCommand->output_file) {
                    currCommand->output_file = BG_REDIRECT;
                }
            }
            if (currCommand->input_file) {
                redirectIO(currCommand->input_file, 0, "input");
            }
            if (currCommand->output_file) {
                redirectIO(currCommand->output_file, 1, "output");
            }
            execvp(currCommand->argv[0], currCommand->argv);
            perror("execvp");
            fflush(stdout);
            exit(1);
            break;
        default:
            if (!currCommand->is_bg || disableBGProcess){
                // Setup signal blocking while foreground process runs
                sigset_t blockedSet;
                sigset_t defaultSet;
                sigemptyset(&blockedSet);
                sigaddset(&blockedSet, SIGTSTP);
                sigprocmask(SIG_BLOCK, &blockedSet, &defaultSet);

                childPid = waitpid(childPid, &childStatus, 0);      // run as foreground process
                lastFGProcess = childStatus;
                if (WIFSIGNALED(childStatus)) {
                    printf("terminated by signal %d\n", WTERMSIG(childStatus));
                    fflush(stdout);
                }
                // unblock signals
                sigprocmask(SIG_SETMASK, &defaultSet, NULL);
            } else {
                // Add background process to array
                addBgProcess(childPid);
            }
    }
    checkBgProcesses();
}

void freeCommandLine(struct command_line *currCommand) {
    // Function to free memory dynamically allocated for command line elements
    // Arguments:
    // currCommand: pointer to command_line structure

    for (int i = 0; i < currCommand->argc; i++) {
        free(currCommand->argv[i]);
    }
    if (currCommand->input_file) {
        free(currCommand->input_file);
    }
    if (currCommand->output_file) {
        free(currCommand->output_file);
    }
    free(currCommand);
}
