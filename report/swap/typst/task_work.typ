#let work(
  doc
) = {
  [
= Ход работы

*Репозиторий с исходным кодом:* #link("https://github.com/NightSkumbry/xv6-os-labs/tree/lab-swap")[https://github.com/NightSkumbry/xv6-os-labs/tree/lab-swap].

== Подключение диска подкачки и обобщение драйвера VirtIO (`kernel/virtio_disk.c`)

Для хранения вытесненных страниц в `Makefile` добавлено создание отдельного образа `swap.img` размером 32 МБ (`truncate -s 32M swap.img`), что при размере страницы `PGSIZE = 4096` байт даёт `SWAP_SLOTS = 8192` слотов (`kernel/param.h`). Образ подключается к QEMU как второе устройство `virtio-blk-device` на шине `virtio-mmio-bus.1` (`VIRTIO1 = 0x10002000L`, `VIRTIO1_IRQ = 2` в `kernel/memlayout.h`).

Чтобы прерывания от второго диска корректно доставлялись процессорным ядрам, в `kernel/plic.c` включён приоритет и разрешение прерывания `VIRTIO1_IRQ` для каждого харта, а в `devintr()` (`kernel/trap.c`) добавлена маршрутизация на `virtio_disk_intr(1)`. При старте ядра в `main()` инициализируются оба контроллера (`virtio_disk_init(0)` и `virtio_disk_init(1)`).

В `kernel/virtio_disk.c` одиночная структура `disk` заменена на массив `disk[2]` с независимыми спинлоками `"virtio_disk0"` и `"virtio_disk1"`. Общая логика постановки DMA-цепочки из 3 дескрипторов и ожидания завершения операции вынесена в `virtio_disk_submit(dev, sector, addr, len, write, b, req)`:
- для файловой системы (`dev = 0`) сохранена обёртка `virtio_disk_rw(struct buf *b, int write)`, работающая блоками `BSIZE = 1024` байт и пробуждающая поток через `wakeup(b)`;
- для области подкачки (`dev = 1`) реализована функция `virtio_disk_rw_page(uint64 pa, uint slot, int write)`, передающая в цепочку целый 4 КБ фрейм (`PGSIZE`, сектор `slot * (PGSIZE / 512)`) и ожидающая пробуждения на локальной структуре запроса `struct swap_io_req` без задействования буферного кэша `bio.c`.

== Формат PTE, таблица кадров `coremap` и битовая карта `slotmap`

Для учёта состояния вытесненных и используемых страниц в `kernel/riscv.h` определены аппаратный флаг обращения `PTE_A = (1L << 6)` и программный бит `PTE_SWAP = (1L << 9)` (свободный бит `9` поля `RSW`). При вытеснении страницы флаг `PTE_V` сбрасывается, выставляется `PTE_SWAP`, в битах `10..63` записывается номер слота, а права доступа `PTE_R | PTE_W | PTE_X | PTE_U` сохраняются на месте:

```c
*pte = ((uint64)slot << 10) | flags | PTE_SWAP;
```

В `kernel/swap.h` и `kernel/swap.c` описаны две основные структуры ядра (размещены в секции `.bss`, т.к. `swapinit()` вызывается в `main()` сразу после `kinit()` и не требует сложной динамической аллокации):

#figure(
  table(
    columns: (1.6fr, 1.15fr, 1.85fr),
    inset: 4.5pt,
    align: (left, left, left),
    table.header([*Структура / константа*], [*Размер / диапазон*], [*Назначение*]),
    [`coremap.pages` (`PHYSPAGES`)], [`(PGSTOP - KERNBASE) / PGSIZE`], [Состояние каждого 4 КБ физического кадра (`pagetable` и `va | flags`) под защитой `coremap.lock`.],
    [`SWAPPABLE = 1L`, `PINNED = 2L`], [биты `0..1` поля `page->va`], [Младшие биты выровненного по `PGSIZE` адреса хранят флаги возможности вытеснения и пинирования.],
    [`coremap.clock_hand`], [`0 .. PHYSPAGES - 1`], [Текущая позиция стрелки алгоритма замещения Clock.],
    [`slotmap.bitmap` (`BITMAP_CHUNKS`)], [`8192 / 64 = 128` слов `uint64`], [Битовая карта занятости слотов на `swap.img` (`0` — свободен, `1` — занят) и счётчик `free_count` под `slotmap.lock`.]
  ),
  caption: [Структуры данных подсистемы свопинга в `kernel/swap.h` и `kernel/swap.c`]
) <tab-swap-structs>

Соглашение о собственности в `coremap`: если `page->pagetable == 0`, кадр считается ядерным (стек ядра, таблица страниц, балласт или свободный кадр) и никогда не выбирается жертвой. При вытеснении суперстраницы (`PTE_SUPER` находятся в области `[PGSTOP, PHYSTOP)`) также не участвуют в `coremap`.

Функция `slot_alloc()` пропускает полностью заполненные 64-битные слова проверкой `chunk == ~0ULL`, находит свободный бит и декрементирует `slotmap.free_count`; `slot_free(slot)` проверяет диапазон и инвариант повторного освобождения. В `kernel/kalloc.c` добавлен защищённый спинлоком `kmem.lock` счётчик `free_ram_pages`, а при исчерпании `kmem.freelist` функция `kalloc()` вызывает `swap_out()` для освобождения одного 4 КБ кадра.

== Трёхпроходный алгоритм Clock (`swap_out`) и подкачка (`swap_in`)

Алгоритм выбора жертвы в `swap_out()` работает под `coremap.lock` и выполняет до 3 полных обходов `coremap.pages` начиная с `coremap.clock_hand`:
1. *Проход 0 (холодные данные):* пропускает страницы с `PTE_X` (код) и `PINNED`; у страниц с `PTE_A == 1` сбрасывает `PTE_A` и выполняет `sfence_vma()`, давая «второй шанс»; выбирает первую неисполняемую 4 КБ страницу с `PTE_A == 0`.
2. *Проход 1 (включая код):* если все неисполняемые страницы оказались горячими (или отсутствуют), проход повторяется с допуском `PTE_X`-страниц, также сбрасывая устаревший `PTE_A` перед окончательным выбором.
3. *Проход 2 (резервный):* выбирает любую доступную `SWAPPABLE && !PINNED` 4 КБ страницу.

Чтобы не удерживать спинлок `coremap.lock` на время медленной записи страницы на диск, передача кадра разделена на три фазы:

```c
coremap.clock_hand = (idx + 1) % PHYSPAGES;
page->va |= PINNED;
pa = PTE2PA(*pte);
flags = PTE_FLAGS(*pte) & (PTE_R | PTE_W | PTE_X | PTE_U);
*pte = ((uint64)slot << 10) | flags | PTE_SWAP;
sfence_vma();
release(&coremap.lock);

virtio_disk_rw_page(pa, slot, 1);

acquire(&coremap.lock);
page->va = 0;
page->pagetable = 0;
wakeup(page);
release(&coremap.lock);
```

Перевод `*pte` в `PTE_SWAP` происходит атомарно до освобождения `coremap.lock`, а флаг `PINNED` не даёт `swap_unregister_addr()` или другому ядру вмешаться в кадр до завершения записи на диск. После `virtio_disk_rw_page(..., 1)` метаданные `coremap` обнуляются, спящие наблюдатели пробуждаются, и `pa` возвращается из `kalloc()`.

Функция `uint64 swap_in(pagetable_t pagetable, uint64 va, pte_t *pte, int pin)` возвращает физический адрес `pa` (или `0` при ошибке):
1. Читает `slot` и `flags` из `*pte`, выделяет кадр `mem = kalloc()`.
2. Загружает содержимое страницы с диска `virtio_disk_rw_page((uint64)mem, slot, 0)`.
3. Если у страницы установлен бит `PTE_X`, вызывает `icache_fence()` (`fence.i`) для синхронизации кэша инструкций RISC-V с кэшем данных.
4. Восстанавливает отображение `*pte = PA2PTE(mem) | flags | PTE_V | PTE_A; sfence_vma();`, освобождает слот `slot_free(slot)` и регистрирует кадр с маской `SWAPPABLE | (pin ? PINNED : 0)`. Если вызывающий код запрашивает `pin == 1`, кадр рождается уже запиненным, что исключает окно вытеснения между `swap_in()` и обращением ядра к `pa`.

== Пинирование, защита от гонок между ядрами и интеграция в VM, `trap.c` и `exec.c`

В конфигурации QEMU `-smp 3` несколько хартов работают параллельно: пока один харт транслирует адрес пользователя (`copyin`/`copyout`/`fork`/`sbrk`), другой харт в `kalloc() -> swap_out()` может выбрать этот же кадр жертвой и перевести `*pte` в `PTE_SWAP`. Обычная проверка `*pte & PTE_V` без удержания `coremap.lock` создаёт состояние гонки.

Для закрытия этого окна реализована пара функций `swap_pin_pte(pte_t *pte)` и `swap_unpin_pa(uint64 pa)`:

```c
uint64
swap_pin_pte(pte_t *pte)
{
  for (;;) {
    acquire(&coremap.lock);
    pte_t entry = *pte;
    if ((entry & PTE_V) == 0) {
      release(&coremap.lock);
      return 0;
    }
    uint64 pa = PTE2PA(entry);
    if ((entry & PTE_SUPER) == 0 && pa >= KERNBASE && pa < PGSTOP &&
        coremap.pages[PA2IDX(pa)].pagetable != 0) {
      struct phys_page_info *page = &coremap.pages[PA2IDX(pa)];
      if (page->va & PINNED) {
        sleep_prepare(page);
        release(&coremap.lock);
        sleep();
        continue;
      }
      page->va |= PINNED;
    }
    release(&coremap.lock);
    return pa;
  }
}
```

После `swap_pin_pte(pte)` адрес `pa` для 4 КБ кадра гарантированно остаётся в RAM до вызова `swap_unpin_pa(pa)`. На базе этого примитива переработаны следующие компоненты:

1. *`walkaddr_pin(pagetable, va, perm)` (`kernel/vm.c`):* заменила прежний `walkaddr()`. Под `coremap.lock` вызывает `swap_pin_pte(pte)`: если страница валидна — проверяет `req = PTE_U | perm` (при отказе сразу снимает пин через `swap_unpin_pa(pa)`), если вытеснена (`PTE_SWAP` с требуемыми правами) — подкачивает её сразу с `pin = 1` через `swap_in()`.
2. *`copyout()`, `copyin()` и `copyinstr()` (`kernel/vm.c`):* используют `walkaddr_pin(..., PTE_W)` для записи и `walkaddr_pin(..., PTE_R)` для чтения, передают `pin = 1` в `vmfault()` при ленивой аллокации и вызывают `swap_unpin_pa(pa0)` сразу после копирования байтов (в `copyinstr()` — обязательно после внутреннего цикла, чтобы пин снимался и при досрочном `break` на `'\0'`).
3. *`uvmunmap()` (`kernel/vm.c`):* захватывает запись через `swap_pin_pte(pte)`. Если `pa == 0` и установлен `PTE_SWAP`, при `do_free != 0` освобождает слот (`slot_free(*pte >> 10)`) и зануляет `*pte`. Для валидной 4 КБ страницы соблюдается строгий порядок: сначала `*pte = 0;`, затем `swap_unpin_pa(pa);`, и только потом `swap_unregister_addr(pa); kfree((void *)pa);` — так `swap_unregister_addr()` не засыпает на собственном `PINNED`, а `swap_out()` уже видит `*pte == 0` и не выберет освобождаемый кадр. При *demotion* суперстраницы новые 4 КБ страницы префикса регистрируются как `SWAPPABLE` сразу после переключения `*pte` на новую таблицу L0.
4. *`uvmcopy()` (`kernel/vm.c`):* для `PTE_V` 4 КБ страниц родителя держит пин на время `kalloc()` + `memmove()`, снимая его до `mappages()`. Для уже вытесненных страниц (`PTE_SWAP`) слот читается напрямую во вновь выделенный кадр потомка (`virtio_disk_rw_page` + `icache_fence()` при `PTE_X`) без лишней подкачки в адресное пространство родителя.
5. *`vmfault(pagetable, psz, va, read, pin)` (`kernel/vm.c`):* за счёт прямого разбора `pte = walk(pagetable, va, 0)` проверяет `PTE_V` (отказ), `PTE_SWAP` (проверка `PTE_U` и `read ? PTE_R : PTE_W` $arrow.r$ `swap_in`) либо выполняет ленивую аллокацию с регистрацией `SWAPPABLE | (pin ? PINNED : 0)`. Избыточная функция `ismapped()` удалена.
6. *`usertrap()` (`kernel/trap.c`):* добавлена обработка `scause == 12` (instruction page fault) и проверка `va < p->sz` перед `walk()`. При `PTE_SWAP` проверяется `PTE_U` и право для конкретного исключения (`12` $arrow.r$ `PTE_X`, `13` $arrow.r$ `PTE_R`, `15` $arrow.r$ `PTE_W`), при ошибке `swap_in()` печатается диагностика и процесс помечается `setkilled(p)`.
7. *`loadseg()` (`kernel/exec.c`):* для загрузки сегментов `.text`/`.data` с диска (где у `.text` нет `PTE_W`, а `readi()` пишет по ядерному адресу) вызывается `walkaddr_pin(pagetable, va + i, 0)`, а `swap_unpin_pa(pa)` выполняется как при ошибке чтения, так и после успешной загрузки каждой страницы.

== Адаптация блокировок ядра к засыпающему аллокатору (`proc.c`, `pipe.c`, `console.c`)

Поскольку `kalloc()` теперь может вызывать `swap_out()`, а `uvmcopy()`, `proc_freepagetable()` и `copyin()`/`copyout()` — ожидать дискового ввода-вывода или снятия чужого `PINNED`, в ядре нельзя удерживать спинлоки при обращении к этим функциям (иначе срабатывает паника планировщика `panic: sched locks`).

В подсистемах управления процессами и ввода-вывода выполнены точечные переработки:

- *`kernel/proc.c`:*
  - функция `freeproc()` разделена на `freeproc_detach(p, &tf, &pt, &sz)` (под `p->lock` забирает указатели `trapframe`/`pagetable`/`sz` и переводит слот в `UNUSED`) и `freeproc_resources(tf, pt, sz)` (освобождает память и таблицы страниц уже без единого спинлока);
  - в `allocproc()` блокировка `p->lock` отпускается сразу после резервирования слота (`p->state = USED`), до вызовов `kalloc()` и `proc_pagetable()`;
  - в `userinit()` блокировка `p->lock` берётся только на финальный перевод `p->state = RUNNABLE`;
  - в `kfork()` отказ `uvmcopy()` освобождает ресурсы через пару `freeproc_detach()` / `freeproc_resources()` без удержания `np->lock`;
  - в `kwait()` состояние `pp->xstate` копируется в локальную переменную, оба спинлока (`pp->lock` и `wait_lock`) отпускаются на время `copyout()`, после чего перепроверяется условие `pp->parent != p || pp->state != ZOMBIE`, а очистка ресурсов зомби (`freeproc_resources`) вынесена после снятия локов.
- *`kernel/pipe.c`:*
  - `pipewrite()` и `piperead()` переведены на пакетный обмен через локальный буфер `char buf[64]` на стеке: спинлок `pi->lock` освобождается на время `copyin()`/`copyout()` и берётся снова для записи/чтения кольцевого буфера. При неполной ошибке диапазона выполняется побайтовый фолбэк, а ожидание места в `pipewrite()` вынесено в `pipe_wait_writable()`.
- *`kernel/console.c`:*
  - в `consoleread()` спинлок `cons.lock` временно отпускается на время вызова `either_copyout()` и захватывается обратно после переноса байта.

== Системные вызовы отладки и тестирование

Для управляемого воспроизведения нехватки RAM/swap и проверки инвариантов добавлены два диагностических системных вызова:
- `int swap_balloon(int keep_ram_pages, int reserve_swap_slots)` (`SYS_swap_balloon = 25`): сначала резервирует `reserve_swap_slots` слотов в виде `PTE_SWAP`-записей (пока в RAM достаточно места для таблиц страниц), затем забирает 4 КБ кадры сверх `keep_ram_pages` как обычные `PTE_V` страницы без регистрации в `coremap`. При ошибке или завершении процесса-баллона `uvmunmap()` и `freewalk()` автоматически возвращают все кадры, таблицы и слоты;
- `uint64 swap_stats(int what)` (`SYS_swap_stats = 26`): возвращает `free_ram_pages()` при `what == 0`, `free_swap_pages()` при `what == 1` и `(uint64)-1` для недопустимого аргумента.

На их основе разработан набор из 9 изолированных тестов в `user/swaptest.c`:

#figure(
  table(
    columns: (1.2fr, 2.3fr),
    inset: 4.5pt,
    align: (left, left),
    table.header([*Тест*], [*Проверяемое поведение и инварианты*]),
    [`stats_sanity`], [Проверка возврата ошибки при некорректных аргументах `swap_stats(99)` и отрицательных параметрах `swap_balloon`, проверка начальных значений `free_ram_pages > 0` и `free_swap_pages == SWAP_SLOTS`.],
    [`overcommit`], [Баллон на 512 кадров и выделение 1024 4 КБ страниц; проверка появления `PTE_SWAP`, обратного чтения (`scause == 13`), перезаписи (`scause == 15`) и целостности данных при прямом обходе.],
    [`clock_priority`], [Периодический подогрев региона `hot` во время роста буфера давления: число вытесненных страниц `cold` строго больше `0` и больше числа вытесненных `hot`-страниц.],
    [`swap_syscalls`], [Вытеснение буферов `buf_in`, `buf_out` и строки `path_page` в `PTE_SWAP`, затем передача через `pipe` (`copyin`/`copyout`) и запуск `/echo` через `exec` (`copyinstr`).],
    [`swap_code`], [Пошаговое выделение по 1 странице с обновлением `PTE_A` только у резидентных страниц (`!is_swapped_va`), вытеснение изолированной функции `cold_code_fn1` (`PTE_X`) на проходе `Pass 1` и её корректное исполнение по `scause == 12` с `icache_fence()`.],
    [`fork_and_leaks`], [`fork()` при наличии одновременно `PTE_V` и `PTE_SWAP` страниц: проверка независимого копирования слотов и изоляции памяти родителя и потомка.],
    [`lazy_and_swap`], [Совместная работа `sbrklazy()` и свопинга: нетронутый хвост остаётся `pte == 0` и аллоцируется нулями, а ранее затронутые и вытесненные страницы восстанавливают свои данные без затирания в `vmfault()`.],
    [`out_of_swap`], [Исчерпание RAM и `swap.img`: синхронный возврат `SBRK_ERROR` при `sbrk(PGSIZE)` и безопасное завершение процесса ядром при `sbrklazy` без паники.],
    [`leak_check`], [Контроль инварианта `swap_after <= swap_before` и `ram_after + swap_after == ram_before + swap_before` после всех тестов (учитывая вытеснение 15 холодных страниц спящих фоновых процессов `init`/`sh`).]
  ),
  caption: [Сценарии тестирования в `user/swaptest.c`]
) <tab-swap-tests>

При отладке `do_swap_code` было установлено, что простой проход по массиву больше доступной RAM постоянно сбрасывает `PTE_A` на соседних резидентных `!PTE_X`-страницах при каждом `swap_in()`, из-за чего `Pass 0` каждый раз находит жертву и не доходит до `Pass 1`. Переход к пошаговому `sbrk(PGSIZE)` с обновлением `PTE_A` только для резидентных страниц (`!is_swapped_va(vj)` через `pgpte`) гарантировал достижение `Pass 1` и вытеснение `cold_code_fn1`.

После финальных правок в Docker-окружении на QEMU (`-m 128M -smp 3`) успешно пройдены:
- комплексный прогон `runtests`: `shebangtest: ALL PASSED` (11 тестов), `hugepagetest: ALL PASSED` (9 тестов) и `swaptest: ALL PASSED` (`OK [leak_check]: ram=28320 swap=8177 (bg_swapped=15)`);
- полный набор регрессионных тестов Xv6 `usertests -q`: `ALL TESTS PASSED`.

#doc
]
}
