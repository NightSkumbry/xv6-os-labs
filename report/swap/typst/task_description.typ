#let description(
  doc
) = {
  [
= Цель

Реализовать в ядре учебной операционной системы Xv6 (архитектура RISC-V Sv39, многопроцессорная конфигурация `-smp 3`) подсистему подкачки пользовательских страниц памяти (*swapping*) на отдельный блочный диск `swap.img`, обеспечив вытеснение страниц по алгоритму Clock при исчерпании физической памяти, прозрачную подкачку по page fault и из системных вызовов ядра, потокобезопасное пинирование кадров, переработку спинлоков ядра под засыпающий аллокатор и полную совместимость с суперстраницами, ленивой аллокацией и механизмом `#!`-сценариев.

= Задачи

1. Подключить второй диск `virtio-blk` (`swap.img` размером 32 МБ, `SWAP_SLOTS = 8192`) в `Makefile`, `kernel/memlayout.h`, `kernel/plic.c`, `kernel/trap.c` и обобщить драйвер `kernel/virtio_disk.c` функцией страничного ввода-вывода `virtio_disk_rw_page()`.
2. Ввести флаги `PTE_A` (бит `6`) и `PTE_SWAP` (бит `9` `RSW`) в `kernel/riscv.h`, реализовать в `kernel/swap.h` и `kernel/swap.c` таблицы состояния кадров (`coremap` на диапазон `[KERNBASE, PGSTOP)`) и битовую карту слотов (`slotmap`), а также интегрировать `swap_out()` и счётчик `free_ram_pages` в `kernel/kalloc.c`.
3. Реализовать трёхпроходный алгоритм замещения Clock (`swap_out()`), подкачку страниц (`swap_in()`) с барьером кэша инструкций `icache_fence()` для исполняемого кода (`PTE_X`) и примитивы синхронизации `swap_pin_pte()` / `swap_unpin_pa()`.
4. Встроить работу со свопом и пинированием в подсистему виртуальной памяти (`kernel/vm.c`: `walkaddr_pin()`, `uvmunmap()`, `uvmalloc()`, `uvmcopy()`, `copyout()`, `copyin()`, `copyinstr()`, `vmfault()`), обработчик прерываний (`kernel/trap.c`, включая `scause == 12`) и загрузчик ELF (`kernel/exec.c`).
5. Устранить удержание спинлоков в `kernel/proc.c`, `kernel/pipe.c` и `kernel/console.c` вокруг операций `kalloc()`, `uvmcopy()`, `proc_freepagetable()` и `copyin`/`copyout`, которые при подкачке могут засыпать на дисковом I/O.
6. Добавить отладочные системные вызовы `swap_balloon` (`SYS_swap_balloon = 25`) и `swap_stats` (`SYS_swap_stats = 26`), разработать набор тестов `user/swaptest.c`, подключить его в `runtests` и подтвердить отсутствие регрессий в `usertests`.

#doc
]
}
