/*
 * Курсовой проект: «Формирование и анализ архива событий инфраструктуры»
 * Вариант 29. Кэш-сервер.
 * Автор: Кононыхина А. В., группа бТИИ-262, ВГТУ
 *
 * Программа читает сообщения кэш-сервера, накапливает их в буфере и по
 * регламенту записывает в архив: удаляет дубликаты, ищет запись с
 * максимальным hits и сортирует записи по времени.
 *
 * Формат сообщения: час:минута node hits misses (например, 10:05 1 70 55)
 * Регламент:        через 60 минут ИЛИ при заполнении буфера на 90 %
 * Дубликат:         совпадают node, hits и misses (время не учитывается)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Параметры программы */
#define MAX_EVENTS      10          /* размер оперативного буфера */
#define ARCHIVE_MINUTES 60          /* интервал времени регламента, мин */
#define FILL_PERCENT    90          /* порог заполнения буфера, % */
#define LINE_LEN        100         /* максимальная длина строки сообщения */
#define INPUT_FILE      "events.txt"
#define ARCHIVE_FILE    "archive.txt"
#define END_WORD        "end"       /* строка, которая завершает ввод */

/* Границы значений полей сообщения */
#define MINUTES_IN_HOUR 60
#define LAST_HOUR       23
#define LAST_MINUTE     59
#define MIN_NODE        1
#define EVENT_FIELDS    5           /* число значений в одном сообщении */
#define PERCENT_100     100

/* Коды результатов и причины архивации */
#define NOT_FOUND       (-1)        /* запись не найдена */
#define FILE_ERROR      (-1)        /* ошибка работы с файлом */
#define FIRST_PERIOD    1           /* номер первого архивного периода */
#define REASON_NONE     0           /* архивировать рано */
#define REASON_END      0           /* сообщения закончились */
#define REASON_TIME     1           /* сработало условие по времени */
#define REASON_FILL     2           /* сработало условие по заполнению */
#define REASON_BOTH     (REASON_TIME | REASON_FILL)

/* Пункты меню */
#define MENU_NONE       0           /* пункт не выбран */
#define MENU_FILE       1
#define MENU_KEYBOARD   2
#define MENU_ARCHIVE    3
#define MENU_EXIT       4

/* Логический тип */
typedef enum { FALSE, TRUE } bool_t;

/* Одно событие кэш-сервера */
typedef struct {
    int h;          /* час, 0..23 */
    int m;          /* минута, 0..59 */
    int node;       /* номер узла */
    int hits;       /* число попаданий в кэш */
    int misses;     /* число промахов кэша */
} Event;

/* Счётчики для итогового отчёта */
typedef struct {
    int received;   /* получено сообщений */
    int invalid;    /* из них некорректных */
    int before;     /* записей до фильтрации */
    int duplicates; /* отброшено дубликатов */
    int written;    /* записано в архив */
    int periods;    /* сформировано архивных периодов */
} Stats;

/* ===== Объявления функций (прототипы) ===== */

/* Время события в минутах от начала суток */
int to_minutes(const Event *pevent);

/* Разбор строки сообщения в запись (TRUE - верно, FALSE - ошибка формата) */
bool_t read_event(const char *pline, Event *pevent);
/* Разница между самой поздней и самой ранней записью буфера, мин */
int time_span(const Event buf[], int count);
/* Добавление записи в буфер (TRUE - добавлено, FALSE - буфер полон) */
bool_t add_event(Event buf[], int *pcount, int max_count, Event event);
/* Проверка регламента: REASON_NONE или набор флагов REASON_TIME и REASON_FILL */
int should_archive(const Event buf[], int count);
/* Копирование записей без дубликатов, возвращает их число */
int filter_duplicates(const Event src[], int count, Event dst[]);
/* Индекс записи с максимальным hits (NOT_FOUND, если записей нет) */
int find_max_hits(const Event arr[], int count);
/* Функция сравнения для qsort: по времени по возрастанию */
int compare_by_time(const void *pa, const void *pb);
/* Запись одного периода в архивный файл (TRUE - успех, FALSE - ошибка файла) */
bool_t write_archive(const char *pname, const Event arr[], int count, int period_no);
/* Дубликаты, поиск максимума, сортировка и запись; возвращает число записей */
int archive_buffer(const Event buf[], int count, const char *pname,
                   int period_no, Event *pmax_event);

void finish_period(Event buf[], int *pcount, const char *pname,
                   Stats *pstats, int reason);
/* Вывод итоговых счётчиков */
void print_stats(const Stats *pstats);
/* Вывод архивного файла, возвращает число строк (FILE_ERROR, если файла нет) */
int print_archive(const char *pname);
/* Чтение потока сообщений и архивация по регламенту, возвращает счётчики */
Stats process_stream(FILE *pinput, const char *parchive);

/* ===== Главная функция ===== */


/*
 * Главная функция: выводит приветствие и меню, вызывает обработку сообщений
 * и вывод архива. Работает, пока не выбран пункт «Выход».
 * Алгоритм: цикл «меню - ввод пункта - действие» до пункта MENU_EXIT.
 * Побочные эффекты: вывод на экран, работа с файлами.
 */
int main(void) {
    int choice = MENU_NONE; /* выбранный пункт меню */
    int lines;              /* число строк архива, выведенных на экран */
    char line[LINE_LEN];    /* введённая строка */
    FILE *pinput;           /* входной файл сообщений */
    Stats stats;            /* счётчики обработки */

#ifdef _WIN32
    system("chcp 65001 > nul");     /* русский текст в консоли Windows (UTF-8) */
#endif
    printf("Программа формирует архив событий кэш-сервера (вариант 29).\n");
    printf("Сообщения вида «10:05 1 70 55» накапливаются в буфере и по\n");
    printf("регламенту (60 минут или 90 %% буфера) записываются в архив:\n");
    printf("без дубликатов и по возрастанию времени.\n");

    do {
        printf("\n===== Меню =====\n");
        printf("%d - Обработать сообщения из файла %s\n", MENU_FILE, INPUT_FILE);
        printf("%d - Ввести сообщения с клавиатуры (конец ввода - строка %s)\n",
               MENU_KEYBOARD, END_WORD);
        printf("%d - Показать содержимое архива\n", MENU_ARCHIVE);
        printf("%d - Выход\n", MENU_EXIT);
        printf("Ваш выбор: ");
        if (fgets(line, LINE_LEN, stdin) == NULL) {
            break;
        }
        if (sscanf(line, "%d", &choice) != 1) {
            choice = MENU_NONE;
        }

        switch (choice) {
        case MENU_FILE:         /* сообщения из файла events.txt */
            pinput = fopen(INPUT_FILE, "r");
            if (pinput == NULL) {
                printf("Ошибка: файл %s не найден\n", INPUT_FILE);
            } else {
                stats = process_stream(pinput, ARCHIVE_FILE);
                fclose(pinput);
                print_stats(&stats);
            }
            break;
        case MENU_KEYBOARD:     /* сообщения с клавиатуры */
            printf("Вводите сообщения вида 10:05 1 70 55, в конце введите %s\n",
                   END_WORD);
            stats = process_stream(stdin, ARCHIVE_FILE);
            print_stats(&stats);
            break;
        case MENU_ARCHIVE:      /* просмотр архива */
            lines = print_archive(ARCHIVE_FILE);
            if (lines == FILE_ERROR) {
                printf("Архив ещё не создан\n");
            } else if (lines == 0) {
                printf("Архив пуст\n");
            }
            break;
        case MENU_EXIT:         /* завершение работы */
            printf("Работа программы завершена\n");
            break;
        default:
            printf("Такого пункта меню нет\n");
            break;
        }
    } while (choice != MENU_EXIT);

    return 0;
}

/*
 * Разбирает строку сообщения и проверяет значения полей.
 * pline - строка вида «час:минута node hits misses»,
 * pevent - указатель на запись, которую нужно заполнить.
 * Алгоритм: sscanf выделяет пять чисел и лишний символ (он выявляет мусор
 * в конце строки); затем проверяются число значений и диапазоны полей.
 * Возвращает TRUE, если сообщение верно, иначе FALSE (запись не меняется).
 */
bool_t read_event(const char *pline, Event *pevent) {
    int h, m;               /* час и минута */
    int node;               /* номер узла */
    int hits, misses;       /* попадания и промахи */
    int n;                  /* число прочитанных значений */
    char extra;             /* лишний символ в конце строки */

    n = sscanf(pline, "%d:%d %d %d %d %c", &h, &m, &node, &hits, &misses, &extra);
    if (n != EVENT_FIELDS) {
        return FALSE;
    }
    if (h < 0 || h > LAST_HOUR || m < 0 || m > LAST_MINUTE) {
        return FALSE;
    }
    if (node < MIN_NODE || hits < 0 || misses < 0) {
        return FALSE;
    }

    pevent->h = h;
    pevent->m = m;
    pevent->node = node;
    pevent->hits = hits;
    pevent->misses = misses;
    return TRUE;
}
/*
 * Переводит время события в минуты от начала суток.
 * pevent - указатель на событие.
 * Возвращает число минут.
 */
int to_minutes(const Event *pevent) {
    return pevent->h * MINUTES_IN_HOUR + pevent->m;
}


/*
 * Находит разницу между самым поздним и самым ранним временем записей буфера.
 * buf - буфер записей, count - число записей в нём.
 * Алгоритм: в цикле по записям обновляются самое раннее и самое позднее время.
 * Возвращает разницу в минутах (0, если записей нет).
 */
int time_span(const Event buf[], int count) {
    int i;                  /* номер записи */
    int current;            /* время текущей записи, мин */
    int earliest, latest;   /* самое раннее и самое позднее время, мин */

    if (count <= 0) {
        return 0;
    }
    earliest = to_minutes(&buf[0]);
    latest = earliest;
    for (i = 1; i < count; i++) {
        current = to_minutes(&buf[i]);
        if (current < earliest) {
            earliest = current;
        }
        if (current > latest) {
            latest = current;
        }
    }
    return latest - earliest;
}

/*
 * Добавляет событие в конец буфера.
 * buf - буфер, pcount - указатель на число записей, max_count - размер буфера,
 * event - добавляемая запись.
 * Алгоритм: если буфер полон, запись не добавляется (контроль границ массива).
 * Возвращает TRUE, если запись добавлена, и FALSE, если буфер полон.
 * Побочный эффект: увеличивает *pcount на 1.
 */
bool_t add_event(Event buf[], int *pcount, int max_count, Event event) {
    if (*pcount >= max_count) {
        return FALSE;
    }
    buf[*pcount] = event;
    (*pcount)++;
    return TRUE;
}

/*
 * Проверяет регламент: прошло ли 60 минут ИЛИ заполнен ли буфер на 90 %.
 * buf - буфер, count - число записей в нём.
 * Алгоритм: время сравнивается с порогом; заполнение сравнивается целыми
 * числами (count * 100 и MAX_EVENTS * 90), чтобы не использовать дробные.
 * Возвращает REASON_NONE, если архивировать рано, иначе набор флагов:
 * REASON_TIME - сработало время, REASON_FILL - сработало заполнение.
 */
int should_archive(const Event buf[], int count) {
    int reason = REASON_NONE;   /* результат проверки */

    if (count <= 0) {
        return REASON_NONE;
    }
    if (time_span(buf, count) >= ARCHIVE_MINUTES) {
        reason = reason | REASON_TIME;
    }
    if (count * PERCENT_100 >= MAX_EVENTS * FILL_PERCENT) {
        reason = reason | REASON_FILL;
    }
    return reason;
}

/*
 * Копирует записи без дубликатов (совпадают node, hits и misses).
 * src - исходные записи, count - их число, dst - массив для результата.
 * Алгоритм: каждая запись src сравнивается с уже скопированными записями dst;
 * если такой записи нет, она копируется. Остаётся запись, пришедшая раньше.
 * Возвращает число записей в dst. Исходный массив не меняется.
 */
int filter_duplicates(const Event src[], int count, Event dst[]) {
    int i, j;               /* номера записей в src и в dst */
    int n = 0;              /* число записей в dst */
    bool_t found;           /* TRUE, если такая запись уже есть в dst */

    for (i = 0; i < count; i++) {
        found = FALSE;
        for (j = 0; j < n && !found; j++) {
            if (src[i].node == dst[j].node && src[i].hits == dst[j].hits &&
                src[i].misses == dst[j].misses) {
                found = TRUE;
            }
        }
        if (!found) {
            dst[n] = src[i];
            n++;
        }
    }
    return n;
}

/*
 * Ищет запись с максимальным значением hits (линейный поиск).
 * arr - массив записей, count - их число.
 * Алгоритм: в цикле запоминается номер лучшей записи; новая запись становится
 * лучшей только при строго большем hits, поэтому из равных остаётся первая.
 * Возвращает номер записи или NOT_FOUND, если записей нет.
 */
int find_max_hits(const Event arr[], int count) {
    int i;                  /* номер записи */
    int best = NOT_FOUND;   /* номер лучшей записи */

    for (i = 0; i < count; i++) {
        if (best == NOT_FOUND || arr[i].hits > arr[best].hits) {
            best = i;
        }
    }
    return best;
}

/*
 * Функция сравнения для qsort: сравнивает записи по времени.
 * pa, pb - указатели на две записи типа Event.
 * Алгоритм: вычисляется время обеих записей в минутах, возвращается разность.
 * Возвращает число меньше нуля, если первая запись раньше, больше нуля, если
 * позже, и 0, если время одинаково.
 */
int compare_by_time(const void *pa, const void *pb) {
    const Event *pfirst = (const Event *)pa;    /* первая запись */
    const Event *psecond = (const Event *)pb;   /* вторая запись */

    return to_minutes(pfirst) - to_minutes(psecond);
}

/*
 * Записывает записи одного периода в архивный файл.
 * pname - имя файла, arr - записи, count - их число, period_no - номер периода.
 * Алгоритм: для первого периода файл создаётся заново, для остальных
 * дополняется; затем пишутся заголовок периода и по строке на каждую запись.
 * Возвращает TRUE при успехе и FALSE, если файл открыть не удалось.
 * Побочный эффект: изменяет файл на диске.
 */
bool_t write_archive(const char *pname, const Event arr[], int count, int period_no) {
    FILE *pfile;            /* архивный файл */
    int i;                  /* номер записи */

    pfile = fopen(pname, period_no == FIRST_PERIOD ? "w" : "a");
    if (pfile == NULL) {
        return FALSE;
    }
    fprintf(pfile, "# Период %d\n", period_no);
    for (i = 0; i < count; i++) {
        fprintf(pfile, "%02d:%02d %d %d %d\n", arr[i].h, arr[i].m,
                arr[i].node, arr[i].hits, arr[i].misses);
    }
    fclose(pfile);
    return TRUE;
}

/*
 * Обрабатывает буфер: удаляет дубликаты, ищет запись с максимальным hits,
 * сортирует по времени и записывает в архив. Исходный буфер не меняется.
 * buf - буфер, count - число записей, pname - имя архива,
 * period_no - номер периода, pmax_event - сюда записывается запись с max hits.
 * Алгоритм: дубликаты удаляются во вспомогательный массив, затем поиск,
 * сортировка qsort и запись архива.
 * Возвращает число записанных записей, 0 - если буфер пуст,
 * FILE_ERROR - если файл записать не удалось. На экран ничего не выводит.
 */
int archive_buffer(const Event buf[], int count, const char *pname,
                   int period_no, Event *pmax_event) {
    Event clean[MAX_EVENTS];    /* записи без дубликатов */
    int unique;                 /* число записей в clean */
    int best;                   /* номер записи с максимальным hits */

    if (count <= 0) {
        return 0;
    }
    unique = filter_duplicates(buf, count, clean);
    best = find_max_hits(clean, unique);
    *pmax_event = clean[best];
    qsort(clean, unique, sizeof(Event), compare_by_time);
    if (!write_archive(pname, clean, unique, period_no)) {
        return FILE_ERROR;
    }
    return unique;
}

/*
 * Завершает период накопления: архивирует буфер, выводит отчёт по периоду,
 * обновляет счётчики и очищает буфер.
 * buf - буфер, pcount - указатель на число записей, pname - имя архива,
 * pstats - указатель на счётчики, reason - причина архивации
 * (REASON_END, REASON_TIME, REASON_FILL или REASON_BOTH).
 * Алгоритм: archive_buffer, затем обновление счётчиков и вывод отчёта.
 * Побочные эффекты: вывод на экран, запись файла, *pcount становится 0.
 * При ошибке записи файла выводит сообщение, буфер не очищается.
 */
void finish_period(Event buf[], int *pcount, const char *pname,
                   Stats *pstats, int reason) {
    Event best;             /* запись с максимальным hits */
    int span;               /* разница времени в буфере, мин */
    int result;             /* число записанных записей */

    span = time_span(buf, *pcount);
    result = archive_buffer(buf, *pcount, pname, pstats->periods + 1, &best);
    if (result == FILE_ERROR) {
        printf("Ошибка: не удалось записать файл %s\n", pname);
        return;
    }
    if (result == 0) {
        return;
    }

    pstats->before += *pcount;
    pstats->duplicates += *pcount - result;
    pstats->written += result;
    pstats->periods++;

    printf("\nПериод %d закрыт: ", pstats->periods);
    if (reason == REASON_TIME) {
        printf("прошло %d мин (Δt = %d мин)\n", ARCHIVE_MINUTES, span);
    } else if (reason == REASON_FILL) {
        printf("буфер заполнен на %d%% (Δt = %d мин)\n", FILL_PERCENT, span);
    } else if (reason == REASON_BOTH) {
        printf("сработали оба условия (Δt = %d мин)\n", span);
    } else {
        printf("сообщения закончились (Δt = %d мин)\n", span);
    }
    printf("  Записей в буфере:     %d\n", *pcount);
    printf("  Удалено дубликатов:   %d\n", *pcount - result);
    printf("  Записано в архив:     %d\n", result);
    printf("  Максимальный hits:    %02d:%02d узел %d, hits %d, misses %d\n",
           best.h, best.m, best.node, best.hits, best.misses);

    *pcount = 0;            /* буфер очищается логически */
}

/*
 * Выводит на экран итоговые счётчики обработки.
 * pstats - указатель на счётчики.
 */
void print_stats(const Stats *pstats) {
    printf("\n----- Итог обработки -----\n");
    printf("Получено сообщений:          %d\n", pstats->received);
    printf("Некорректных сообщений:      %d\n", pstats->invalid);
    printf("Записей до фильтрации:       %d\n", pstats->before);
    printf("Отброшено как дубликаты:     %d\n", pstats->duplicates);
    printf("Записано в архив:            %d\n", pstats->written);
    printf("Архивных периодов:           %d\n", pstats->periods);
}

/*
 * Выводит архивный файл на экран.
 * pname - имя архивного файла.
 * Алгоритм: файл читается построчно, строки выводятся и считаются.
 * Возвращает число выведенных строк или FILE_ERROR, если файла нет.
 */
int print_archive(const char *pname) {
    FILE *pfile;            /* архивный файл */
    char line[LINE_LEN];    /* прочитанная строка */
    int n = 0;              /* число выведенных строк */

    pfile = fopen(pname, "r");
    if (pfile == NULL) {
        return FILE_ERROR;
    }
    while (fgets(line, LINE_LEN, pfile) != NULL) {
        printf("%s", line);
        n++;
    }
    fclose(pfile);
    return n;
}

/*
 * Читает сообщения из файла или с клавиатуры, накапливает буфер и архивирует
 * его по регламенту. Чтение заканчивается в конце файла или на строке «end».
 * pinput - поток ввода (файл или stdin), parchive - имя архивного файла.
 * Алгоритм: строка читается и разбирается; верная запись добавляется в буфер
 * (если буфер полон, период закрывается); после каждой записи проверяется
 * регламент. Остаток буфера в конце потока тоже архивируется.
 * Возвращает счётчики обработки.
 * Побочные эффекты: вывод на экран, запись архивного файла.
 */
Stats process_stream(FILE *pinput, const char *parchive) {
    Stats stats = { 0, 0, 0, 0, 0, 0 }; /* счётчики */
    Event buffer[MAX_EVENTS];           /* оперативный буфер */
    Event event;                        /* прочитанная запись */
    int count = 0;                      /* число записей в буфере */
    int reason;                         /* результат проверки регламента */
    char line[LINE_LEN];                /* прочитанная строка */

    while (fgets(line, LINE_LEN, pinput) != NULL) {
        if (strncmp(line, END_WORD, strlen(END_WORD)) == 0) {
            break;
        }
        if (line[0] == '\n' || line[0] == '\r') {
            continue;                   /* пустая строка */
        }

        stats.received++;
        if (!read_event(line, &event)) {
            stats.invalid++;
            printf("Сообщение %d пропущено: неверный формат\n", stats.received);
            continue;
        }
        if (!add_event(buffer, &count, MAX_EVENTS, event)) {
            finish_period(buffer, &count, parchive, &stats, REASON_FILL);
            add_event(buffer, &count, MAX_EVENTS, event);
        }
        reason = should_archive(buffer, count);
        if (reason != REASON_NONE) {
            finish_period(buffer, &count, parchive, &stats, reason);
        }
    }

    if (count > 0) {                    /* остаток буфера в конце потока */
        finish_period(buffer, &count, parchive, &stats, REASON_END);
    }
    return stats;
}
