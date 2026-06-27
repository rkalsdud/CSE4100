/* $begin shellmain */
#include "csapp.h"
#include "myshell.h"
#include<errno.h>
#define MAXARGS   128

sigset_t mask, prev;
volatile sig_atomic_t fgPid = 0; //포그라운드 프로세스의 pid를 저장하는 변수
jobNode jobs[64]; //job 리스트
int currentJobId = 0; //현재 job 번호 저장하는 변수

/* Function prototypes */
void eval(char *cmdline);
int parseline(char *buf, char **argv);
int builtin_command(char **argv); 

void evalPipe(char *cmdline, int bg);
void preprocess_quotes(char *buf);
void restore_spaces(char **argv);
void fgbg(char **argv); //fg, bg 명령어 처리 함수
int changeDirectory(char* args[]); //cd 명령어 처리 함수
int addJob(pid_t pid, char* cmdline, int num); //job 리스트에 job 추가
void deleteJob(pid_t pid); //job 리스트에서 job 삭제
void sigintHandler (int sig); //SIGINT 핸들러
void sigchldHandler(int sig); //SIGCHLD 핸들러
void sigtstpHandler(int sig); //SIGTSTP 핸들러
jobNode* findJob(pid_t pid); //pid로 job 찾는 함수, 없으면 NULL 반환

int main() 
{
    char cmdline[MAXLINE]; /* Command line */

    currentDirectory = (char*)malloc(sizeof(char)*MAXLINE); //cwd 공간 할당

    //SIGINT가 발생했을 때, 프롬프트를 다시 띄우기 위해 Flag를 설정 하면 안 된다.
    struct sigaction sa;
    sa.sa_handler = sigintHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // SA_RESTART를 넣지 않음으로써 fgets가 NULL을 반환하게 함
    sigaction(SIGINT, &sa, NULL);//Signal이 아닌 sigaction을 사용하여 SIGINT 핸들러 등록

    sa.sa_handler = sigtstpHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // SA_RESTART를 넣지 않음으로써 fgets가 NULL을 반환하게 함
    sigaction(SIGTSTP, &sa, NULL);//Signal이 아닌 sigaction을 사용하여 SIGTSTP 핸들러 등록

    Signal(SIGCHLD, sigchldHandler); //SIGCHLD 핸들러 등록
    Sigemptyset(&mask);
    Sigaddset(&mask, SIGCHLD);

    Signal(SIGTTIN, SIG_IGN); //SIGTTIN 무시
    Signal(SIGTTOU, SIG_IGN); //SIGTTOU 무시

    while (1) {
	/* Read */

	printf("CSE4100-SP-P2 > ");       
    fflush(stdout);

	if (!fgets(cmdline, MAXLINE, stdin)) {
	    if (feof(stdin))
		exit(0);
	    else continue; //프롬프트 재출력
	}

	if (feof(stdin))
	    exit(0);

	/* Evaluate */
	eval(cmdline);
    } 
}
/* $end shellmain */
  
/* $begin eval */
/* eval - Evaluate a command line */
void eval(char *cmdline) 
{
    char *argv[MAXARGS]; /* Argument list execve() */
    char buf[MAXLINE], buf_copy[MAXLINE];   /* Holds modified command line */
    int bg;              /* Should the job run in bg or fg? */
    pid_t pid;           /* Process id */
    
    strcpy(buf, cmdline);

    preprocess_quotes(buf); //따옴표 처리
    strcpy(buf_copy, buf); //파이프라인 처리에서 원본 명령어 라인 유지하기 위해 복사본 생성
    bg = parseline(buf, argv); 
    if (argv[0] == NULL)  
	return;   /* Ignore empty lines */

    if (strchr(buf_copy, '|') != NULL) { //파이프가 포함되어 있으면 evalPipe 함수로 처리
        evalPipe(buf_copy, bg);
        return;
    }
    
    restore_spaces(argv); //특수 문자를 공백으로 복구

    if (!builtin_command(argv)) { //quit -> exit(0), & -> ignore, other -> run
        Sigprocmask(SIG_BLOCK, &mask, &prev); //SIGCHLD 블록
        if ((pid=Fork())==0){ //child process
            setpgid(0, 0); //쉘과 자식 프로세스의 그룹을 분리
            Signal(SIGINT, SIG_DFL); //핸들러 등록 해제

            //실행 파일 처리
            if (strchr(argv[0], '/') != NULL) { //명령어에 '/'가 있으면 바로 실행
                if (execve(argv[0], argv, environ) < 0) {
                    printf("%s: Command not found.\n", argv[0]);
                    exit(0);
                }
            }                                                                                                                                                 

            char fullPath[MAXLINE];
            char *path = strdup(getenv("PATH")); //PATH에서 실행 파일 찾기
            char *token = strtok(path, ":"); //PATH를 :로 구분

            while (token != NULL) {
                sprintf(fullPath, "%s/%s", token, argv[0]);
                if (access(fullPath, X_OK) == 0) { //실행 파일을 찾았으면 루프 탈출
                    break;
                }
                token = strtok(NULL, ":");
            }

            if (execve(fullPath, argv, environ) < 0) {	//ex) /bin/ls ls -al &
                printf("%s: Command not found.\n", argv[0]);
                exit(0);
            }
        }
        fgPid=pid;
        if (pid < 0) {
            printf("Fork error: %s\n", strerror(errno));
            return;
        }
        
        int jobId = addJob(pid, cmdline, 1); //job 리스트에 job 추가
        jobs[jobId-1].state = Running; //job 상태 설정
        currentJobId = jobId; //현재 job ID 업데이트

        /* Parent waits for foreground job to terminate */
        if (!bg){ 
            tcsetpgrp(STDIN_FILENO, pid); //자식 프로세스를 터미널의 포그라운드 프로세스 그룹으로 설정
            while (fgPid != 0) {
                Sigsuspend(&prev); 
            }
        }
        else//when there is background process!
            printf("%d %s", pid, cmdline);

        Sigprocmask(SIG_SETMASK, &prev, NULL); //SIGCHLD 언블록
    }
    tcsetpgrp(STDIN_FILENO, getpid()); //자식 프로세스가 종료된 후, 쉘을 터미널의 포그라운드 프로세스 그룹으로 설정
    return;
}

/* If first arg is a builtin command, run it and return true */
int builtin_command(char **argv) 
{
    if (!strcmp(argv[0], "jobs")){ //jobs 명령어, 실행 중인 job 리스트 출력
        for (int i = 0; i < 64; i++) {
            if (jobs[i].pids[0] != 0) { //존재하는 job이 있으면
                printf("[%d] (%s) %s", i + 1, jobs[i].state == Running ? "Running" : "Stopped", jobs[i].cmdline);
            }
        }
        return 1;
    }

    if (!strcmp(argv[0], "quit")) /* quit command */{
        free(currentDirectory); //cwd 공간 해제
        exit(0);
    }
	

    if (!strcmp(argv[0], "cd")) { //change directory, cd는 쉘 내부 명령어
        changeDirectory(argv);
        return 1;
    }

    if (!strcmp(argv[0], "exit")){ //exit, 모든 자식 프로세스를 종료시키고 쉘 종료
        for (int i = 0; i < 64; i++) {
            if (jobs[i].pids[0] != 0) { //존재하는 job이 있으면
                Kill(-jobs[i].pids[0], SIGINT); //job의 프로세스 그룹에 SIGINT 신호 전송
            }
        }
        free(currentDirectory); //cwd 공간 해제
        exit(0);
    }

    if (!strcmp(argv[0], "fg") || !strcmp(argv[0], "bg")){
        fgbg(argv); //fg, bg 명령어 처리
        return 1;
    }

    if (!strcmp(argv[0], "kill")){
        if (argv[1] == NULL) { //인자가 없는 경우
            printf("kill: command requires PID or %%jobid argument\n");
            return 1;
        }
        int targetPid = 0;
        int targetJobIndex = -1;

        //두 번째 인자가 pid인지, JobID인지, cmdline인지 구분
        if (isdigit(argv[1][0])) { //숫자로 시작하면 pid 또는 jobId로 간주
            int id = atoi(argv[1]);
            if (id > 0 && id <= 64 && jobs[id-1].pids[0] != 0) { //jobId인 경우
                targetPid = jobs[id-1].pids[0];
                targetJobIndex = id - 1;
            } else { //pid인 경우
                for (int i = 0; i < 64; i++) {
                    if (jobs[i].pids[0] == id) {
                        targetPid = id;
                        targetJobIndex = i;
                        break;
                    }
                }
            }
        } 
        else if (argv[1][0] == '%') { //%로 시작하면 jobId로 간주
            int id = atoi(argv[1] + 1);
            if (id > 0 && id <= 64 && jobs[id-1].pids[0] != 0) {
                targetPid = jobs[id-1].pids[0];
                targetJobIndex = id - 1;
            } else {
                printf("%s: No such job\n", argv[1]);
                return;
            }
        }
        else { //문자열로 간주하여 cmdline과 일치하는 job 찾기
            for (int i = 0; i < 64; i++) {
                if (jobs[i].pids[0] != 0) {
                    if (strstr(jobs[i].cmdline, argv[1]) != NULL) {
                        targetPid = jobs[i].pids[0];
                        targetJobIndex = i;
                        break;
                    }
                }
            }
        }

        // 2. 예외 처리: 문자열과 일치하는 프로세스가 없는 경우
        if (targetPid == 0) {
            printf("%s: No such job\n", argv[1]);
            return;
        }

        // 3. SIGCONT 시그널 전송하여 죽이기
        Kill(-targetPid, SIGKILL);
        return 1;
    }

    if (!strcmp(argv[0], "&"))    /* Ignore singleton & */
	return 1;
    return 0;                     /* Not a builtin command */
}
/* $end eval */

/* $begin parseline */
/* parseline - Parse the command line and build the argv array */
int parseline(char *buf, char **argv) 
{
    char *delim;         /* Points to first space delimiter */
    int argc;            /* Number of args */
    int bg;              /* Background job? */

    if (buf[strlen(buf)-1] == '\n') {
        buf[strlen(buf)-1] = ' ';  /* Replace trailing '\n' with space */
    }
    while (*buf && (*buf == ' ')) /* Ignore leading spaces */
	buf++;

    /* Build the argv list */
    argc = 0;
    while ((delim = strchr(buf, ' '))) {
	argv[argc++] = buf;
	*delim = '\0';
	buf = delim + 1;
	while (*buf && (*buf == ' ')) /* Ignore spaces */
            buf++;
    }
    argv[argc] = NULL;
    
    if (argc == 0)  /* Ignore blank line */
	return 1;

    /* Should the job run in the background? */
    if ((bg = (*argv[argc-1] == '&')) != 0)
	argv[--argc] = NULL;

    return bg;
}
/* $end parseline */


void evalPipe(char *cmdline, int bg) {
    char *argv[MAXARGS];
    char *buf = strdup(cmdline);
    char *cmds[MAXARGS];
    int num_cmds = 0;


    // 파이프 기호를 기준으로 명령어 분할
    char *token = strtok(buf, "|");
    while (token != NULL) {
        cmds[num_cmds++] = token;
        token = strtok(NULL, "|");
    }

    int fd[2]; //파일 디스크립터
    int prev_fd = -1; //이전 파이프의 읽기 끝
    pid_t pid;
    pid_t groupID=0; // 파이프라인의 jobID

    Sigprocmask(SIG_BLOCK, &mask, &prev); 

    int tempJobID=0;
    for (int i = 0; i < num_cmds; i++) {
        // 마지막 명령어가 아닐 때만 새로운 파이프 개통
        if (i < num_cmds - 1) {
            if (pipe(fd) < 0) { //fd[0]: 입력용, fd[1]: 출력용
                perror("pipe error");
                exit(1);
            }
        }

        if ((pid = Fork()) == 0) {
            if (i==0) groupID = getpid(); //첫 번째 자식 프로세스의 pid를 jobID로 사용 
            setpgid(0, groupID); //나머지 자식 프로세스는 첫 번째 자식과 같은 그룹으로 설정

            Sigprocmask(SIG_SETMASK, &prev, NULL); 
            Signal(SIGINT, SIG_DFL); 

            // 입력 방향 전환: 이전 파이프의 읽기 끝을 표준 입력으로
            if (prev_fd != -1) { 
                dup2(prev_fd, STDIN_FILENO);
                close(prev_fd);
            }
            
            // 출력 방향 전환: 현재 파이프의 쓰기 끝을 표준 출력으로
            if (i < num_cmds - 1) { 
                close(fd[0]); 
                dup2(fd[1], STDOUT_FILENO); 
                close(fd[1]);
            }

            preprocess_quotes(cmds[i]); //따옴표 처리
            bg = parseline(cmds[i], argv);
            restore_spaces(argv); //특수 문자를 공백으로 복구 

            if (strchr(argv[0], '/') != NULL) { 
                if (execve(argv[0], argv, environ) < 0) {
                    printf("%s: Command not found.\n", argv[0]);
                    exit(0);
                }
            }                                                                                                                                                 

            char fullPath[MAXLINE];
            char *path = strdup(getenv("PATH")); 
            char *dir = strtok(path, ":"); 
            int found = 0;

            while (dir != NULL) {
                sprintf(fullPath, "%s/%s", dir, argv[0]);
                if (access(fullPath, X_OK) == 0) { 
                    found = 1;
                    break;
                }
                dir = strtok(NULL, ":");
            }

            if (found && execve(fullPath, argv, environ) < 0) {
                printf("%s: Command not found.\n", argv[0]);
                exit(0);
            } else if (!found) {
                printf("%s: Command not found.\n", argv[0]);
                exit(0);
            }
        }

        // 부모 프로세스
        if (i==0){
            tempJobID = addJob(pid, cmdline, num_cmds); //job 리스트에 job 추가
            jobs[tempJobID-1].state = Running; 
            currentJobId = tempJobID;
        }
        jobs[tempJobID-1].pids[i] = pid; //job 리스트에 자식 프로세스의 PID 저장

        if (i==0) groupID = pid; //첫 번째 자식 프로세스의 pid를 jobID로 사용
        setpgid(pid, groupID); //모든 자식 프로세스를 같은 그룹으로 설정

        if (!bg && i == num_cmds - 1) { 
            tcsetpgrp(STDIN_FILENO, groupID); //자식 프로세스를 터미널의 포그라운드 프로세스 그룹으로 설정
            fgPid = groupID; //포그라운드 프로세스 그룹의 PID 저장
        }
        // 사용한 파일 식별자 닫기 및 다음 자식을 위해 읽기 끝 갱신
        if (prev_fd != -1) close(prev_fd);
        if (i < num_cmds - 1) {
            close(fd[1]);
            prev_fd = fd[0];
        }
    }

    // 파이프라인의 가장 마지막 프로세스의 종료를 대기
    if (!bg) { 
        while (fgPid != 0) {
            Sigsuspend(&prev); 
        }
    } else {
        printf("[%d] %d \n", tempJobID, groupID);
    }

    Sigprocmask(SIG_SETMASK, &prev, NULL); 

    tcsetpgrp(STDIN_FILENO, getpid()); //자식 프로세스가 종료된 후, 쉘을 터미널의 포그라운드 프로세스 그룹으로 설정
    free(buf);
}


// 문자열에서 따옴표를 제거하고 내부의 특수 문자로 임시 치환하는 함수
void preprocess_quotes(char *buf) {
    char quote_char = 0;
    char *read_ptr = buf;
    char temp[MAXLINE*3];
    char *write_ptr = temp;

    while (*read_ptr != '\0') {
        if ((*read_ptr == '"' || *read_ptr == '\'') && (quote_char == 0 || quote_char == *read_ptr)) {
            if (quote_char == 0) quote_char = *read_ptr; 
            else quote_char = 0;                         
            read_ptr++; 
        } else {
            if (quote_char != 0) {
                
                if (*read_ptr == ' ') *write_ptr = '\x01';
                else if (*read_ptr == '|') *write_ptr = '\x02';
                else if (*read_ptr == '&') *write_ptr = '\x03';
                else *write_ptr = *read_ptr;
            } else {
                if (*read_ptr == '|' || *read_ptr=='&'){//해당 기호 앞뒤로 공백 삽입
                    *write_ptr++=' ';
                    *write_ptr++ = *read_ptr;
                    *write_ptr=' ';
                }
                else *write_ptr = *read_ptr;
            }
            write_ptr++;
            read_ptr++;
        }
    }
    *write_ptr = '\0'; 
    strcpy(buf, temp);
}

// 특수 문자를 원래 기호로 원상 복구하는 함수
void restore_spaces(char **argv) {
    for (int i = 0; argv[i] != NULL; i++) {
        for (int j = 0; argv[i][j] != '\0'; j++) {
            if (argv[i][j] == '\x01') argv[i][j] = ' '; 
            else if (argv[i][j] == '\x02') argv[i][j] = '|';
            else if (argv[i][j] == '\x03') argv[i][j] = '&';
        }
    }
}

//fg, bg 명령어 처리 함수
void fgbg(char **argv) {
    if (argv[1] == NULL) {
        if (currentJobId == 0) {
            printf("No current job\n");
            return;
        }
        argv[1] = (char*)malloc(sizeof(char)*MAXLINE);
        sprintf(argv[1], "%d", currentJobId); //currentJobId를 문자열
        fgbg(argv); //재귀 호출하여 처리
        free(argv[1]);
        return;
    }

    int targetPid = 0;
    int targetJobIndex = -1;

    //두 번째 인자가 pid인지, JobID인지, cmdline인지 구분
    if (isdigit(argv[1][0])) { //숫자로 시작하면 pid 또는 jobId로 간주
        int id = atoi(argv[1]);
        if (id > 0 && id <= 64 && jobs[id-1].pids[0] != 0) { //jobId인 경우
            targetPid = jobs[id-1].pids[0];
            targetJobIndex = id - 1;
        } else { //pid인 경우
            for (int i = 0; i < 64; i++) {
                if (jobs[i].pids[0] == id) {
                    targetPid = id;
                    targetJobIndex = i;
                    break;
                }
            }
        }
    } 
    else if (argv[1][0] == '%') { //%로 시작하면 jobId로 간주
        int id = atoi(argv[1] + 1);
        if (id > 0 && id <= 64 && jobs[id-1].pids[0] != 0) {
            targetPid = jobs[id-1].pids[0];
            targetJobIndex = id - 1;
        } else {
            printf("%s: No such job\n", argv[1]);
            return;
        }
    }
    else { //문자열로 간주하여 cmdline과 일치하는 job 찾기
        for (int i = 0; i < 64; i++) {
            if (jobs[i].pids[0] != 0) {
                if (strstr(jobs[i].cmdline, argv[1]) != NULL) {
                    targetPid = jobs[i].pids[0];
                    targetJobIndex = i;
                    break;
                }
            }
        }
    }

    // 2. 예외 처리: 문자열과 일치하는 프로세스가 없는 경우
    if (targetPid == 0) {
        printf("%s: No such job\n", argv[1]);
        return;
    }

    Sigprocmask(SIG_BLOCK, &mask, &prev); //SIGCHLD 블록
    

    // 4. fg와 bg 명령어에 따른 분기 처리
    if (!strcmp(argv[0], "fg")) {
        jobs[targetJobIndex].state = Running;
        tcsetpgrp(STDIN_FILENO, targetPid);
        fgPid = targetPid;

        kill(-targetPid, SIGCONT);
        while (fgPid != 0) {
            Sigsuspend(&prev);
        }
    } else { // "bg" 인 경우
        jobs[targetJobIndex].state = Running;
        printf("[%d] (%d) %s", targetJobIndex + 1, targetPid, jobs[targetJobIndex].cmdline);
        kill(-targetPid, SIGCONT);
    }
    
    Sigprocmask(SIG_SETMASK, &prev, NULL); //SIGCHLD 언블록
}

//작성된 함수들

int changeDirectory(char** argv){

	if (argv[1] == NULL) { //두 번째 인자가 없는 경우 홈 디렉토리로 이동
		chdir(getenv("HOME")); 
		return 1;
	}

	else{ //두 번째 인자가 있는 경우
		if (chdir(argv[1]) == -1) {//chdir 수행, 실패 시 오류 메시지 출력
			printf(" %s: no such directory\n", argv[1]);
            return -1;
		}
	}

	return -1;
}

void sigintHandler (int sig) {
    write(STDOUT_FILENO, "\n", 1); // 줄바꿈 문자 출력
    if (fgPid != 0) { //자식 프로세스가 실행 중인 경우
        Kill(-fgPid, SIGINT); // 자식 프로세스 그룹에 SIGINT 신호 전송
    }
    return; 
}

void sigchldHandler(int sig) {
    pid_t pid;
    int status;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED)) > 0){
        jobNode* job = findJob(pid);
        
        if (WIFSTOPPED(status)) { 
            // 현재 포어그라운드 그룹이 정지된 경우에만 대기 해제
            if (job != NULL && job->pids[0] == fgPid) fgPid = 0; 
            if (job != NULL) job->state = STOPPED; 
            currentJobId = job->jobId; 
            continue; 
        }
        
        if (job != NULL) {
            job->finished++; // 프로세스 수거 카운트 증가
            
            //파이프라인의 모든 자식 프로세스가 종료되었을 때
            if (job->finished == job->num_processes) { 
                if (job->pids[0] == fgPid) { // 해당 그룹이 포어그라운드였다면
                    fgPid = 0; // 쉘 대기 해제
                }
                deleteJob(pid); // job 삭제
            }
        }
    }
    return;
}

int addJob(pid_t pid, char* cmdline, int num) {
    for (int i=0;i<64;i++){
        jobNode* job = &jobs[i];
        if (job-> num_processes==0){ //빈 슬롯
            job->pids[0] = pid; // PID 저장
            job->num_processes = num; // 프로세스 수 저장
            job->jobId = i+1; // job 번호 할당 
            strncpy(job->cmdline, cmdline, MAXLINE); // 명령어 라인 저장
            job->state = Running; // job 상태를 RUNNING으로 설정
            return job->jobId; // 할당된 job 번호 반환
        }
    }
    return -1;
}

void deleteJob(pid_t pid) {
    jobNode* job = findJob(pid); // PID를 가진 job 찾기
    if (job != NULL && job->num_processes == job->finished) { // job이 존재하는 경우
        job->num_processes = 0; // 프로세스 수 초기화하여 빈 슬롯으로 만듦
        job->state = 0; // job 상태 초기화
        job->finished = 0; // 종료된 프로세스 수 초기화
        job->pids[0]=0; // PID 초기화
        memset(job->cmdline, 0, MAXLINE); // 명령어 라인 초기화
    }
}

void sigtstpHandler(int sig) {
    write(STDOUT_FILENO, "\n", 1); // 줄바꿈 문자 출력
    if (fgPid != 0) { // 자식 프로세스가 실행 중인 경우
        Kill(-fgPid, SIGTSTP); // 자식 프로세스 그룹에 SIGTSTP 신호 전송
        tcsetpgrp(STDIN_FILENO, getpgrp()); // 터미널 제어권을 쉘로 반환
    }
    return; 
}

jobNode* findJob(pid_t pid) {
    for (int i = 0; i < 64; i++) {
        jobNode* job = &jobs[i];
        for (int j = 0; j < job->num_processes; j++) {
            if (job->pids[j] == pid) { // 해당 PID를 가진 job을 찾음
                return job; // job을 반환
            }
        }
    }
    return NULL; // job을 찾지 못한 경우
}