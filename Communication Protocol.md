# Specyfikacja protokołu komunikacyjnego (TCP)

### Format ramki

| Pole | Rozmiar | Typ | Opis | 
| ----- | ----- | ----- | ----- | 
| **`MSG_TYPE`** | 1 bajt | `uint8_t` | Kod operacji, jak na PSIW. | 
| **`PAYLOAD_LEN`** | 2 bajty | `uint16_t` | Długość sekcji wiadomosci w bajtach w porządku sieciowym (**Big Endian**, `htons`/`ntohs`). | 
| **`PAYLOAD`** | `N` bajtów | `uint8_t[]` | Właściwe dane wiadomości (może mieć długość `0`, jeśli sam kod operacji wystarcza). | 

### Zasady serializacji typów danych

* **Liczby całkowite wielobajtowe (`uint16_t`, `uint32_t`):** Zawsze przesyłane w porządku sieciowym (**Network Byte Order / Big Endian**).

* **Ciągi znaków (nicki, nazwy pokoi, hasła, pojedyncze litery):** Kodowane w **UTF-8** bez znaku terminatora `\0`.

## 2. Słownik komunikatów: Klient $\rightarrow$ Serwer (`0x01 – 0x7F`)

| Kod | Nazwa | Struktura `PAYLOAD` | Opis | 
| ----- | ----- | ----- | ----- | 
| `0x01` | `C2S_LOGIN` | `[len: 1B][nick: len B]` | Żądanie rejestracji nicku po nawiązaniu połączenia TCP. | 
| `0x02` | `C2S_CREATE_ROOM` | `[len: 1B][room_name: len B]` | Utworzenie nowego pokoju gry (klient automatycznie staje się jego liderem). | 
| `0x03` | `C2S_JOIN_ROOM` | `[room_id: 4B]` | Próba dołączenia do istniejącego pokoju o statusie `oczekująca`. | 
| `0x04` | `C2S_LEAVE_ROOM` | *(brak – 0B)* | Opuszczenie poczekalni lub trwającej rozgrywki i powrót do lobby. | 
| `0x05` | `C2S_START_GAME` | *(brak – 0B)* | Żądanie rozpoczęcia gry (akceptowane tylko od aktualnego lidera przy min. 2 graczach). | 
| `0x06` | `C2S_GUESS_LETTER` | `[char_len: 1B][utf8_char: 1-2B]` | Zgłoszenie litery w trakcie aktywnej rundy (obsługuje znaki ASCII oraz polskie znaki UTF-8). | 
| `0x07` | `C2S_PING` | *(brak – 0B)* | Opcjonalny sygnał podtrzymania połączenia (*keep-alive* dla routerów NAT w sieciach WAN). | 

## 3. Słownik komunikatów: Serwer $\rightarrow$ Klient (`0x80 – 0xFF`)

### A. Autoryzacja i Lobby (Synchronizacja przyrostowa)

| Kod | Nazwa | Struktura `PAYLOAD` | Opis | 
| ----- | ----- | ----- | ----- | 
| `0x80` | `S2C_ERROR` | `[err_code: 1B]` | Odrzucenie żądania klienta wraz z jednoznacznym kodem przyczyny (patrz Sekcja 4). | 
| `0x81` | `S2C_LOGIN_OK` | `[player_id: 4B][max_players: 1B][max_errors: 1B]` | Potwierdzenie przyjęcia nicku oraz przekazanie parametrów konfiguracyjnych serwera. | 
| `0x82` | `S2C_LOBBY_SNAPSHOT` | `[count: 2B]` + `count` $\times$ (`[room_id: 4B][status: 1B][curr_players: 1B][name_len: 1B][name: name_len B]`) | Pełna lista gier wysyłana **wyłącznie raz** przy wejściu lub powrocie gracza do lobby. `status`: `0` = oczekująca, `1` = w trakcie. | 
| `0x83` | `S2C_ROOM_UPDATED` | `[room_id: 4B][status: 1B][curr_players: 1B][name_len: 1B][name: name_len B]` | **Delta:** Wysyłane do graczy w lobby po utworzeniu pokoju, zmianie liczby graczy lub zmianie statusu gry. | 
| `0x84` | `S2C_ROOM_REMOVED` | `[room_id: 4B]` | **Delta:** Wysyłane do graczy w lobby, gdy pokój zostaje usunięty (wszyscy wyszli lub gra się zakończyła). | 

### B. Poczekalnia i zarządzanie uczestnikami

| Kod | Nazwa | Struktura `PAYLOAD` | Opis | 
| ----- | ----- | ----- | ----- | 
| `0x90` | `S2C_ROOM_JOINED` | `[room_id: 4B][leader_id: 4B][count: 1B]` + `count` $\times$ (`[player_id: 4B][nick_len: 1B][nick: nick_len B]`) | Potwierdzenie wejścia do pokoju wraz z listą obecnych w nim graczy i ID lidera. | 
| `0x91` | `S2C_PLAYER_JOINED` | `[player_id: 4B][nick_len: 1B][nick: nick_len B]` | Powiadomienie dla obecnych w pokoju o dołączeniu nowego gracza. | 
| `0x92` | `S2C_PLAYER_LEFT` | `[player_id: 4B][new_leader_id: 4B][reason: 1B]` | Powiadomienie o opuszczeniu pokoju/gry przez gracza. `reason`: `0` = wyjście dobrowolne, `1` = zerwanie połączenia, `2` = timeout nieaktywności. Zawiera ID nowego lidera. | 

### C. Rozgrywka i podsumowanie

| Kod | Nazwa | Struktura `PAYLOAD` | Opis | 
| ----- | ----- | ----- | ----- | 
| `0xA0` | `S2C_ROUND_START` | `[word_byte_len: 1B][masked_word: word_byte_len B]` | Rozpoczęcie gry lub wylosowanie kolejnego hasła (np. `_ _ A _ _`). | 
| `0xA1` | `S2C_LETTER_HIT` | `[player_id: 4B][new_score: 2B][word_byte_len: 1B][masked_word: word_byte_len B]` | Rozgłoszenie poprawnego odgadnięcia litery, zaktualizowanego wyniku gracza oraz nowego stanu hasła. | 
| `0xA2` | `S2C_LETTER_MISS` | `[player_id: 4B][errors_count: 1B][is_eliminated: 1B]` | Rozgłoszenie błędnej litery i wzrostu licznika błędów gracza. Jeśli `is_eliminated == 1`, gracz staje się obserwatorem. | 
| `0xA3` | `S2C_GAME_OVER` | `[winner_id: 4B][count: 1B]` + `count` $\times$ (`[player_id: 4B][score: 2B][errors: 1B]`) | Zakończenie rozgrywki (pozostał 1 aktywny gracz) i rozesłanie końcowej tabeli wyników. | 

## 4. Kody błędów (`S2C_ERROR` – `0x80`) i rozwiązywanie konfliktów

| Kod błędu | Stała | Opis sytuacji konfliktowej | 
| ----- | ----- | ----- | 
| `0x01` | `ERR_NICK_TAKEN` | Wybrany nick jest już używany przez innego połączonego gracza. | 
| `0x02` | `ERR_ROOM_FULL` | Pokój osiągnął limit graczy ułamek sekundy przed przetworzeniem żądania dołączenia. | 
| `0x03` | `ERR_GAME_ALREADY_STARTED` | Gra w wybranym pokoju rozpoczęła się ułamek sekundy przed próbą dołączenia. | 
| `0x04` | `ERR_ROOM_NOT_FOUND` | Pokój o podanym `room_id` już nie istnieje. | 
| `0x05` | `ERR_NOT_ENOUGH_PLAYERS` | Lider kliknął Start, ale w tym samym momencie współgracz opuścił pokój (liczba graczy < 2). | 
| `0x06` | `ERR_NOT_LEADER` | Żądanie startu gry zostało wysłane przez gracza niebędącego liderem pokoju. | 
| `0x07` | `ERR_COOLDOWN_ACTIVE` | Gracz wysłał kolejną literę przed upływem czasu blokady (cooldownu) skonfigurowanego na serwerze. | 
| `0x08` | `ERR_LETTER_ALREADY_GUESSED` | Wyścig liter – inny gracz zdążył zgadnąć tę samą poprawną literę ułamek sekundy wcześniej (brak punktu i brak błędu). | 
| `0x09` | `ERR_LETTER_ALREADY_MISSED` | Podana błędna litera była już sprawdzana w bieżącym haśle (serwer informuje gracza bez naliczania kolejnego błędu). | 
| `0x0A` | `ERR_PLAYER_ELIMINATED` | Wyeliminowany gracz (obserwator) próbował wysłać literę. | 
