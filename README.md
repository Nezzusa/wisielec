# wisielec
University Network project

Wisielec - TCP online game

Gracz łączy się z serwerem podając adres IP, port oraz swój nick. Jeśli nick jest już zajęty na serwerze, serwer odrzuca go i prosi o podanie innego nicku.
Po poprawnym wybraniu nicku gracz trafia do lobby, w którym widzi bieżącą listę gier na serwerze wraz z ich statusem (oczekująca / w trakcie) oraz aktualną liczbą graczy.
Z lobby gracz może utworzyć nową grę lub dołączyć do istniejącej gry o statusie „oczekująca”. Maksymalna liczba graczy w jednej grze jest określona w pliku konfiguracyjnym serwera (np. 6 graczy). Gracz może w każdej chwili opuścić poczekalnię gry i wrócić do lobby.
Jeśli gracz spróbuje dołączyć do gry, która ułamek sekundy wcześniej się rozpoczęła lub osiągnęła limit miejsc, serwer odsyła komunikat o braku możliwości dołączenia i pozostawia gracza w lobby.
Grę może rozpocząć jej twórca (lub kolejny najdłużej czekający gracz w pokoju, jeśli twórca opuścił grę), pod warunkiem że w grze znajduje się przynajmniej dwóch graczy. Jeśli w chwili kliknięcia przycisku startu jeden z dwóch graczy właśnie opuścił pokój, serwer odrzuca rozpoczęcie gry i informuje o zbyt małej liczbie uczestników.
Po rozpoczęciu gry serwer losuje pierwsze hasło. Gracze widzą zamaskowane hasło z odsłoniętymi odgadniętymi już literami, listę wszystkich uczestników gry, ich aktualną punktację oraz stan wisielca każdego z graczy.
Gracze równocześnie odgadują litery hasła. Aby zapobiec spamowaniu literami, po wysłaniu dowolnej litery gracz ma zablokowaną możliwość wysłania kolejnej przez określony czas (parametr z pliku konfiguracyjnego, np. 2 sekundy). Wysłanie litery przed upływem tego czasu jest odrzucane przez serwer.
Zasady rozstrzygania zgłoszonej litery:
•        Jeśli litera znajduje się w haśle i nie była jeszcze odgadnięta, zostaje odsłonięta u wszystkich graczy, a zgłaszający otrzymuje 1 punkt.
•        Jeśli dwóch graczy wyśle tę samą poprawną literę (zanim stan gry zdąży się zaktualizować na ich ekranach), punkt oraz zaliczenie trafienia otrzymuje gracz, którego wiadomość dotarła do serwera jako pierwsza. Drugi gracz otrzymuje komunikat, że litera została już odgadnięta (bez punktu i bez naliczania błędu).
•        Jeśli litery nie ma w haśle i nie była jeszcze wcześniej sprawdzana, licznik błędów zgłaszającego gracza wzrasta o 1, co jest widoczne na jego wisielcu u wszystkich graczy. Jeśli litera była już wcześniej sprawdzana jako błędna, serwer informuje o tym gracza bez naliczania kolejnego błędu.
Po przekroczeniu maksymalnej dopuszczalnej liczby błędów, (również określonych w pliku konfiguracyjnym) dany gracz odpada z dalszej rozgrywki, pozostaje w rozgrywce jako obserwator, lub może z niej wyjść.
Po odgadnięciu całego hasła serwer zachowuje dotychczasowe punkty oraz aktualny stan wisielca pozostałych w grze uczestników i losuje kolejne hasło.
Serwer monitoruje aktywność graczy podczas rozgrywki – jeśli gracz nie wykona żadnego ruchu przez określony czas (np. ustawiony na 30 sekund), zostaje uznany za nieaktywnego i rozłączony z gry, o czym informowani są pozostali uczestnicy. Analogicznie obsługiwane jest nagłe zerwanie połączenia przez klienta.
Gra kończy się w momencie, gdy w rozgrywce pozostanie tylko jeden aktywny gracz (pozostali odpadli przez przekroczenie limitu błędów lub opuścili grę). Serwer ogłasza go zwycięzcą, wyświetla końcową tabelę wyników, a po zamknięciu podsumowania gracze wracają do lobby i zakończona gra znika z listy.
