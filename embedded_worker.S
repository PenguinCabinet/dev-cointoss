	.section .init.rodata,"a",@progbits
	.balign 16
	.globl cointoss_launcher_start
	.globl cointoss_launcher_end
cointoss_launcher_start:
	.incbin LAUNCHER_IMAGE_PATH
cointoss_launcher_end:

	.balign 16
	.globl cointoss_worker_start
	.globl cointoss_worker_end
cointoss_worker_start:
	.incbin WORKER_IMAGE_PATH
cointoss_worker_end:
	.section .note.GNU-stack,"",@progbits
