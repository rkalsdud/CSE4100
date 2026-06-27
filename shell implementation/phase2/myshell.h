#include "csapp.h"

//작성된 함수들

static char* currentDirectory; //현재 작업 디렉토리 저장하는 변수

int changeDirectory(char* args[]); //cd, 오류 발생시 -1 반환. 정상 작동 시 1 반환

enum state {
    Running,    //실행 중인 job
    STOPPED     //중지된 job
};

typedef struct {
    pid_t pids[64]; //프로세스 그룹의 pid 배열
    int num_processes, finished; //프로세스 그룹 내 프로세스 수
    int jobId; //job 번호
    enum state state; //job 상태
    char cmdline[MAXLINE]; //명령어 라인
} jobNode;

extern jobNode jobs[64]; //job 리스트
extern int currentJobId; //현재 job 번호 저장하는 변수

int addJob(pid_t pid, char* cmdline, int num); //job 리스트에 job 추가

void deleteJob(pid_t pid); //job 리스트에서 job 삭제

//시그널 핸들러

extern volatile sig_atomic_t fgPid; //포그라운드 프로세스의 pid를 저장하는 변수

void sigintHandler (int sig); //SIGINT 핸들러

void sigchldHandler(int sig); //SIGCHLD 핸들러

void sigtstpHandler(int sig); //SIGTSTP 핸들러

jobNode* findJob(pid_t pid); //pid로 job 찾는 함수, 없으면 NULL 반환