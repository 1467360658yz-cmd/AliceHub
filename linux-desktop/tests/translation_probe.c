/* Engine-side translation client used by tst_translation: includes the exact header the
 * POSIX engines compile (cmake/windows/game_translation.h) and performs one request. */
#include "game_translation.h"
#include <stdio.h>

int main(int argc, char **argv)
{
	if (argc != 3 || !argv[1][0])
		return 2;
	char *reply = alicehub_translation_request(argv[1][0], argv[2], NULL);
	printf("%s\n", reply ? reply : "<none>");
	free(reply);
	return 0;
}
