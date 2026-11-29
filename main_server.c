#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h> 
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <time.h>

#define PORT_NUM 1004

void error(const char *msg)
{
	perror(msg);
	exit(1);
}

const char* COLORS[] = {
	"\033[31m", // Red
	"\033[32m", // Green
	"\033[33m", // Yellow
	"\033[34m", // Blue
	"\033[36m"  // Cyan
};
#define NUM_COLORS 5

typedef struct _USR {
	int clisockfd;		// socket file descriptor
	struct _USR* next;	// for linked list queue
	char listIP[INET_ADDRSTRLEN];	// holds ip to print client list
	char username[20];
	int color;
} USR;

USR *head = NULL;
USR *tail = NULL;

pthread_mutex_t client_list_mutex = PTHREAD_MUTEX_INITIALIZER;

void clientList () {
	printf("Current Clients:\n");

	if (head == NULL) {
		printf("No Clients Currently Connected\n");
	}
	else {
		USR* cur = head;
		
		while (cur != NULL) {
			printf("Client ID: %d | IP: %s | Name: %s\n", cur->clisockfd, cur->listIP, cur->username);
			cur = cur->next;
		}
	}

	printf("\n\n");
}

int pick_color() {
	int used[NUM_COLORS] = {0};
	for (USR* cur = head; cur != NULL; cur = cur->next) {
		if (cur->color >= 0 && cur->color < NUM_COLORS) used[cur->color] = 1;
	}
	int c = rand() % NUM_COLORS;
	for (int i = 0; i < NUM_COLORS; i++) {
		int index = (c + i) % NUM_COLORS;
		if (!used[index]) return index;
	}
	return c;
}

void add_tail(int newclisockfd, char* listIP)
{
	if (head == NULL) {
		head = (USR*) malloc(sizeof(USR));
		head->clisockfd = newclisockfd;
		head->next = NULL;
		tail = head;
	} else {
		tail->next = (USR*) malloc(sizeof(USR));
		tail->next->clisockfd = newclisockfd;
		tail->next->next = NULL;
		tail = tail->next;
	}

	strncpy(tail->listIP, listIP, INET_ADDRSTRLEN - 1);
	tail->listIP[INET_ADDRSTRLEN - 1] = '\0';

	tail->username[0] = '\0';
	tail->color = -1;
	tail->color = pick_color();
}

void set_username(int clisockfd, char *name) {
	USR* cur = head;

	while (cur != NULL) {

		if (cur->clisockfd == clisockfd) {
			strncpy(cur->username, name, sizeof(cur->username) - 1);
			cur->username[sizeof(cur->username) - 1] = '\0';
			return;
		}

		cur = cur->next;
	}
}

void removeClient(int clisockfd) {
	USR* cur = head;
	USR* prev = NULL;

	while (cur != NULL) {
		if (cur->clisockfd == clisockfd) {
			if (prev == NULL) {
				head = cur->next;
				if (head == NULL) {
					tail = NULL;
				}
			} else {
				prev->next = cur->next;
				if (cur == tail) {
					tail = prev;
				}
			}
			free(cur);
			return;
		}
		prev = cur;
		cur = cur->next;
	}
}

void broadcast(int fromfd, char* message)
{
	// figure out sender address
	struct sockaddr_in cliaddr;
	socklen_t clen = sizeof(cliaddr);
	if (getpeername(fromfd, (struct sockaddr*)&cliaddr, &clen) < 0) {
		perror("ERROR Unknown sender!");
		return;
	}

	char sender_ip[INET_ADDRSTRLEN];
	strncpy(sender_ip, inet_ntoa(cliaddr.sin_addr), INET_ADDRSTRLEN - 1);
	sender_ip[INET_ADDRSTRLEN - 1] = '\0';

	char sender_name[64] = "Unknown";

	pthread_mutex_lock(&client_list_mutex);

	USR* sender = head;
	while (sender != NULL) {

		if (sender->clisockfd == fromfd) {
			strncpy(sender_name, sender->username, sizeof(sender_name) - 1);
			sender_name[sizeof(sender_name) - 1] = '\0';
			break;
		}

    sender = sender->next;
	}

	// traverse through all connected clients
	USR* cur = head;
	while (cur != NULL) {
		// check if cur is not the one who sent the message
		if (cur->clisockfd != fromfd) {
			char buffer[512];
			memset(buffer, 0, sizeof(buffer));

			int sender_color = sender->color;

			// prepare message
			snprintf(buffer, sizeof(buffer), "%s[%s (%s)] %s\033[0m\n", COLORS[sender_color], sender_name, sender_ip, message);
			int nmsg = strlen(buffer);

			// send!
			int nsen = send(cur->clisockfd, buffer, nmsg, 0);
			if (nsen != nmsg) {
				perror("ERROR send() failed");
			}
		}

		cur = cur->next;
	}

	pthread_mutex_unlock(&client_list_mutex);
}

// used for broadcasting join message to everyone including client who joined
void broadcast_all(const char* announcement)
{
	pthread_mutex_lock(&client_list_mutex);

	USR* cur = head;
	while (cur != NULL) {
		int nmsg = strlen(announcement);
		int nsen = send(cur->clisockfd, announcement, nmsg, 0);
		if (nsen != nmsg) {
			perror("ERROR send() failed");
		}
		cur = cur->next;
	}

	pthread_mutex_unlock(&client_list_mutex);
}

typedef struct _ThreadArgs {
	int clisockfd;
} ThreadArgs;

void* thread_main(void* args)
{

	// make sure thread resources are deallocated upon return
	pthread_detach(pthread_self());

	// get socket descriptor from argument
	int clisockfd = ((ThreadArgs*) args)->clisockfd;
	free(args);

	//-------------------------------
	// Now, we receive/send messages
	char buffer[256];
	int nrcv;

	// get username
	memset(buffer, 0, sizeof(buffer));
	nrcv = recv(clisockfd, buffer, sizeof(buffer) - 1, 0);
	if (nrcv <= 0) {
		pthread_mutex_lock(&client_list_mutex);
		removeClient(clisockfd);
		clientList();
		pthread_mutex_unlock(&client_list_mutex);
		close(clisockfd);
		return NULL;
	}

	// remove newline
	buffer[strcspn(buffer, "\r\n")] = '\0';

	char username[20];
	strncpy(username, buffer, sizeof(username) - 1);
	username[sizeof(username) - 1] = '\0';

	char cli_ip[INET_ADDRSTRLEN] = "0.0.0.0";
	int cli_color = 0;

	pthread_mutex_lock(&client_list_mutex);
	set_username(clisockfd, username);

	// get client ip for joined message
	USR* cur = head;
	while (cur != NULL) {
		if (cur->clisockfd == clisockfd) {
			strncpy(cli_ip, cur->listIP, INET_ADDRSTRLEN - 1);
			cli_ip[INET_ADDRSTRLEN - 1] = '\0';
			cli_color = cur->color;
			break;
		}
		cur = cur->next;
	}

	clientList();
	pthread_mutex_unlock(&client_list_mutex);

	// send join message
	char join_msg[512];
	snprintf(join_msg, sizeof(join_msg), "%s%s (%s) joined the chat room!\033[0m\n", COLORS[cli_color], username, cli_ip);
	broadcast_all(join_msg);

	memset(buffer, 0, sizeof(buffer));
	nrcv = recv(clisockfd, buffer, 255, 0);
	if (nrcv < 0) {
		perror("ERROR recv() failed");
	}

	while (nrcv > 0) {
		// we send the message to everyone except the sender
		broadcast(clisockfd, buffer);

		memset(buffer, 0, sizeof(buffer));
		nrcv = recv(clisockfd, buffer, 255, 0);
		if (nrcv < 0) {
			perror("ERROR recv() failed");
			break;
		}
	}

	// client disconnect
	pthread_mutex_lock(&client_list_mutex);
	removeClient(clisockfd);
	clientList();
	pthread_mutex_unlock(&client_list_mutex);

	close(clisockfd);

	// disconnect announcment
	char leave_msg[512];
	snprintf(leave_msg, sizeof(leave_msg), "%s%s (%s) left the room!\033[0m\n", COLORS[cli_color], username, cli_ip);
	broadcast_all(leave_msg);

	return NULL;

	//-------------------------------

	return NULL;
}

int main(int argc, char *argv[])
{
	srand(time(NULL));

	int sockfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sockfd < 0) error("ERROR opening socket");

	int opt = 1;
	setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

	struct sockaddr_in serv_addr;
	socklen_t slen = sizeof(serv_addr);
	memset((char*) &serv_addr, 0, sizeof(serv_addr));
	serv_addr.sin_family = AF_INET;
	serv_addr.sin_addr.s_addr = INADDR_ANY;	
	serv_addr.sin_port = htons(PORT_NUM);

	int status = bind(sockfd, 
			(struct sockaddr*) &serv_addr, slen);
	if (status < 0) error("ERROR on binding");

	listen(sockfd, 5); // maximum number of connections = 5

	while(1) {
		struct sockaddr_in cli_addr;
		socklen_t clen = sizeof(cli_addr);
		int newsockfd = accept(sockfd, 
			(struct sockaddr *) &cli_addr, &clen);
		if (newsockfd < 0) error("ERROR on accept");

		printf("Connected: %s\n", inet_ntoa(cli_addr.sin_addr));

		pthread_mutex_lock(&client_list_mutex);
		add_tail(newsockfd, inet_ntoa(cli_addr.sin_addr)); // add this new client to the client list
		clientList();
		pthread_mutex_unlock(&client_list_mutex);

		// prepare ThreadArgs structure to pass client socket
		ThreadArgs* args = (ThreadArgs*) malloc(sizeof(ThreadArgs));
		if (args == NULL) error("ERROR creating thread argument");
		
		args->clisockfd = newsockfd;

		pthread_t tid;
		if (pthread_create(&tid, NULL, thread_main, (void*) args) != 0) error("ERROR creating a new thread");
	}

	return 0; 
}