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

#define PORT_NUM 2000
#define maximum_rooom_nums 3

int room_count[maximum_rooom_nums + 1]; //num of users in each room up to a max of 3. 0 = no room exist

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

//one node per connected client
typedef struct _USR {
	int clisockfd;		// socket file descriptor
	struct _USR* next;	// for linked list queue
	char listIP[INET_ADDRSTRLEN];	// holds ip to print client list
	char username[20];
	int color; //index in to colors
	int room; 
} USR;

USR *head = NULL;
USR *tail = NULL;

pthread_mutex_t client_list_mutex = PTHREAD_MUTEX_INITIALIZER; //protects client list and room_count

//prints all connected clients on the server terminal
void clientList () {
	printf("Current Clients:\n");

	if (head == NULL) {
		printf("No Clients Currently Connected\n");
	}
	else {
		USR* cur = head;
		
		while (cur != NULL) {
			printf("Client ID: %d | IP: %s | Room: %d | Name: %s\n", cur->clisockfd, cur->listIP, cur->room, cur->username);
			cur = cur->next;
		}
	}

	printf("\n\n");
}

//picks random color that nobody else in the room is using
int pick_color(int room) {
	int used[NUM_COLORS] = {0};
	for (USR* cur = head; cur != NULL; cur = cur->next) { //marks colors already taken
		if (cur->room == room && cur->color >= 0 && cur->color < NUM_COLORS) used[cur->color] = 1;
	}
	//start at a random color and pick the first available one 
	int c = rand() % NUM_COLORS; 
	for (int i = 0; i < NUM_COLORS; i++) {
		int index = (c + i) % NUM_COLORS;
		if (!used[index]) return index;
	}
	return c;
}

void add_tail(int newclisockfd, char* listIP) //adds a new client to the end of linked list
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
	tail->room = 0; //case: not in a room yet
}

//funds the client by socket and stories its username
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

//removes a client from the linked list and frees it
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

//sends a chat message to all in the senders room (except the sender obviously)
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

	
	USR* sender = head; //find sender to get their name, color, and room
	while (sender != NULL) {

		if (sender->clisockfd == fromfd) {
			strncpy(sender_name, sender->username, sizeof(sender_name) - 1);
			sender_name[sizeof(sender_name) - 1] = '\0';
			break;
		}

    sender = sender->next;
	}


	if (sender == NULL) //if sender not in the list anymore, there is nothing to do
	{
		pthread_mutex_unlock(&client_list_mutex);
		return;
	}

	// traverse through all connected clients
	USR* cur = head;
	while (cur != NULL) {
		//only send to others in the same room who have finished joining
		if (cur->clisockfd != fromfd && cur->room == sender->room && cur->username[0] != '\0') {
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

// sned a join/leave announcement to everyone in one room even including new users
void broadcast_all(const char* announcement, int room)
{
	pthread_mutex_lock(&client_list_mutex);

	USR* cur = head;
	while (cur != NULL) {
		if (cur->room == room && cur->username[0] != '\0')
		{
			int nmsg = strlen(announcement);
			int nsen = send(cur->clisockfd, announcement, nmsg, 0);

			if (nsen != nmsg)
			{
				perror("ERROR send() failed");
			}
		}
		cur = cur->next;
	}

	pthread_mutex_unlock(&client_list_mutex);
}

typedef struct _ThreadArgs {
	int clisockfd;
} ThreadArgs;

void* thread_main(void* args) //runs once per client: room handshake > username > chat loop > disconnect
{
	// make sure thread resources are deallocated upon return
	pthread_detach(pthread_self());

	// get socket descriptor from argument
	int clisockfd = ((ThreadArgs*) args)->clisockfd;
	free(args);


	//room request
	char request[32];
	memset(request, 0, sizeof(request));

	int nreq = recv(clisockfd, request, sizeof(request) - 1, 0);

	if (nreq <= 0) //make sure client disconnected before anything is sent
	{
		pthread_mutex_lock(&client_list_mutex);
		removeClient(clisockfd);
		clientList();
		pthread_mutex_unlock(&client_list_mutex);
		close(clisockfd);
		return NULL;
	}

	request[strcspn(request, "\r\n")] = 0;

	if (strcmp(request, "list") == 0) //no room given -> send the list of open rooms and let user choose
	{
		int rooms_available = 0;
		char room_list[512];

		pthread_mutex_lock(&client_list_mutex);
		strcpy(room_list, "ROOMS\n");

		for (int i = 1; i <= maximum_rooom_nums; i++)
		{
			if (room_count[i] > 0)
			{
				char line[64];
				snprintf(line, sizeof(line), "Room %d: %d %s\n", i, room_count[i], room_count[i] == 1 ? "person" : "people");
				strcat(room_list, line);
				rooms_available++;
			}
		}
		pthread_mutex_unlock(&client_list_mutex);

		if (rooms_available == 0)
		{
			strcpy(request, "new"); //no rooms exists yet so make a new one
		}
		else
		{
			send(clisockfd, room_list, strlen(room_list), 0);

			//wait for the users choice new or room
			memset(request, 0, sizeof(request));
			nreq = recv(clisockfd, request, sizeof(request) - 1, 0);

			if (nreq <= 0)
			{
				pthread_mutex_lock(&client_list_mutex);
				removeClient(clisockfd);
				clientList();
				pthread_mutex_unlock(&client_list_mutex);
				close(clisockfd);
				return NULL;
			}

			request[strcspn(request, "\r\n")] = 0;
		}
	}

	//assign a room

	int my_room = 0; 

	pthread_mutex_lock(&client_list_mutex);

	if (strcmp(request, "new") == 0)
	{
		//take the first empty room
		for (int r = 1; r <= maximum_rooom_nums; r++)
		{
			if (room_count[r] == 0)
			{
				my_room = r;
				break;
			}
		}
	}
	else
	{
		//join an existing room if people are in it
		int r = atoi(request);

		if (r >= 1 && r <= maximum_rooom_nums && room_count[r] > 0)
		{
			my_room = r;
		}
	}

	if (my_room != 0)
	{
		room_count[my_room]++;

		//save the room and pick a unique color for the client
		USR* me = head;

		while (me != NULL)
		{
			if (me->clisockfd == clisockfd)
			{
				me->room = my_room;
				me->color = pick_color(my_room);
				break;
			}

			me = me->next;
		}
	}

	pthread_mutex_unlock(&client_list_mutex);

	//in case of request refusal
	if (my_room == 0)
	{
		const char* fail_msg;
		if (strcmp(request, "new") == 0) fail_msg = "FAIL All rooms are at max capacity\n";
		else fail_msg = "FAIL This room you are trying to access does not exist\n";
		send(clisockfd, fail_msg, strlen(fail_msg), 0);

		pthread_mutex_lock(&client_list_mutex);
		removeClient(clisockfd);
		clientList();
		pthread_mutex_unlock(&client_list_mutex);
		close(clisockfd);
		return NULL;
	}

	//success: tell the client its room #
	char ok_msg[32];
	snprintf(ok_msg, sizeof(ok_msg), "OK %d\n", my_room);
	send(clisockfd, ok_msg, strlen(ok_msg), 0);
	


	// Now, we receive/send messages
	char buffer[256];
	int nrcv;

	// get username
	memset(buffer, 0, sizeof(buffer));
	nrcv = recv(clisockfd, buffer, sizeof(buffer) - 1, 0);
	if (nrcv <= 0) {
		//if a user leaves before typing thier name free their spot for others
		pthread_mutex_lock(&client_list_mutex);
		room_count[my_room]--;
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

	// notify users about the new user in the room
	char join_msg[512];
	snprintf(join_msg, sizeof(join_msg), "%s%s (%s) joined the chat room!\033[0m\n", COLORS[cli_color], username, cli_ip);
	broadcast_all(join_msg, my_room);

	memset(buffer, 0, sizeof(buffer));
	nrcv = recv(clisockfd, buffer, 255, 0);
	if (nrcv < 0) {
		perror("ERROR recv() failed");
	}

	//keep relaying messages until the client disconnects
	while (nrcv > 0) {
		// we send the message to everyone except the sender
		buffer[strcspn(buffer, "\r\n")] = '\0';
		broadcast(clisockfd, buffer);

		memset(buffer, 0, sizeof(buffer));
		nrcv = recv(clisockfd, buffer, 255, 0);
		if (nrcv < 0) {
			perror("ERROR recv() failed");
			break;
		}
	}

	// remove first so the leaving user does not get their leave message
	pthread_mutex_lock(&client_list_mutex);
	room_count[my_room]--;
	removeClient(clisockfd);
	clientList();
	pthread_mutex_unlock(&client_list_mutex);

	close(clisockfd);

	// disconnect announcment
	char leave_msg[512];
	snprintf(leave_msg, sizeof(leave_msg), "%s%s (%s) left the room!\033[0m\n", COLORS[cli_color], username, cli_ip);
	broadcast_all(leave_msg, my_room);

	return NULL;
}

int main(int argc, char *argv[])
{
	srand(time(NULL)); //random colors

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

	while(1) { //important loop: accepts client, adds it to the list, and gives it its own thread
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
