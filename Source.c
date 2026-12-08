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


/* ===== Главная функция ===== */


/*
 * Проверочная главная функция этапа (в конце проекта будет заменена на меню).
 */
int main(void) {
    Event buf[MAX_EVENTS];  /* буфер */
    Event event;            /* прочитанная запись */
    int count = 0;          /* число записей в буфере */
    int i;                  /* номер тестовой строки */
    int reason;             /* результат проверки регламента */
    const char *tests[3] = { "10:05 1 70 55", "10:30 2 80 40", "11:10 3 60 20" };

#ifdef _WIN32
    system("chcp 65001 > nul");     /* русский текст в консоли Windows (UTF-8) */
#endif

    for (i = 0; i < 3; i++) {
        read_event(tests[i], &event);
        add_event(buf, &count, MAX_EVENTS, event);
        reason = should_archive(buf, count);
        printf("Записей: %d, Δt = %d мин, регламент: %d\n",
               count, time_span(buf, count), reason);
    }
    return 0;
}

/* ===== Определения функций ===== */

/*
 * Переводит время события в минуты от начала суток.
 * pevent - указатель на событие.
 * Алгоритм: час умножается на 60 и прибавляется минута.
 * Возвращает число минут.
 */
int to_minutes(const Event *pevent) {
    return pevent->h * MINUTES_IN_HOUR + pevent->m;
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
