[system programming lecture]
<phase 1 README>

-project 2 baseline

csapp.{c,h}
        CS:APP3e functions

myshell.c
        Simple shell example


[흐름]

1. 명령어 처리
2. 시그널 핸들러


[명령어 처리]

builtin_command 함수에서는 입력된 명령어가 jobs 인지, fg / bg 인지, kill 인지 판별한다.


[jobs]

실행 중인 작업들을 출력하기 위해 새로운 자료 구조를 만들었다. 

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

작업들을 jobNode의 배열에 저장한다. 
해당 배열을 전역 변수로 선언해서, 작업들을 모든 함수에서 접근할 수 있도록 했다. 

프로세스가 생성될 때, 파이프라인으로 여러 프로세스가 이어져 있었다면
pids[0]은 리더 프로세스의 pid이고
num_process는 프로세스의 개수, finished는 종료된 프로세스의 개수
cmdline은 원본 입력 문자열이다.

jobs 명령어를 입력 받으면 pids[0]이 0이 아닌 작업들을 형식에 맞춰서 출력한다. 

새로운 작업이 생성되면 addjob을 통해 jobNode 배열에 작업의 메타 데이터들을 저장한다. 


[fg / bg]

fg / bg 명령어를 처리하는 fgbg 함수는 두 번째 인자를 분석한다.
두 번째 인자로는 %'JobID', 'JobID', 'pid', '부분 명령어' 가 될 수 있다.

두 번째 인자에 해당하는 작업을 성공적으로 찾았다면, 해당 작업에 SIGCONT 신호를 보낸다.
해당 작업이 정지된 상태였을 수도 있기 때문이다.

원본 명령어가 fg였다면 터미널 권한을 해당 작업에게 넘겨줘야 한다. 
이 때, 포어그라운드 프로세스가 생겼기 때문에 쉘은 sigsuspend 상태가 된다. 
또, fgPid를 해당 작업의 대표 pid로 갱신하고 해당 작업의 state를 Running으로 바꾼다.

원본 명령어가 bg였다면 해당 작업의 state를 Running으로 바꾼다. 

원본 명령어에 두 번째 인자가 없다면 가장 최근에 조작된 작업을 대상으로 한다. 
해당 작업은 포어그라운드 혹은 백그라운드로 전환된 작업이나, 직전에 멈춘 작업, 직전에 생성된 작업을 의미한다. 


[kill]

kill 명령어를 입력 받았을 때, fgbg의 로직을 이용해서 해당하는 작업에 sigkill 신호를 전송했다. 


[시그널 핸들러]

sigint, sigchld, sigtstp 핸들러를 정의했다. 


[sigint 핸들러]

쉘은 sigint 신호를 받아도 죽지 않고, 포어그라운드 프로세스에 전달한다. 


[sigtstp 핸들러]

쉘은 sigtstp 신호를 받아도 정지하지 않고, 포어그라운드 프로세스에 전달한다. 


[sigchld 핸들러]

해당 핸들러는 waitpid 함수를 통해 정지되거나 종료된 자식 프로세스를 처리한다. 

자식 프로세스가 종료된 상태라면, 해당 프로세스가 속한 작업을 찾아서 finished 필드를 1만큼 증가시킨다.
해당 작업의 finished 가 num_processes와 같아진다면, 작업의 모든 프로세스가 종료된 것이므로 해당 작업을 전역 변수 배열에서 지운다.

자식 프로세스가 정지된 상태라면, 해당 프로세스가 속한 작업을 찾아서 state를 STOPPED로 갱신한다. 
해당 작업은 가장 최근에 정지된 작업이므로 currentJob 이 된다.
또, 해당 작업이 포어그라운드 작업이었다면 fgPid를 0으로 만든다. 
포어그라운드에 아무 작업도 실행되지 않는 상태이기 때문이다. 