#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>


int main()
{

	int fd = open("/etc/hosts.deny", O_RDONLY);
	lseek(fd, 32014, 0);
	char buf[20];
	read(fs, buf, 19);
	buf[19] = '\0';

	  
}
