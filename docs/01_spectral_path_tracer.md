# Spektralny path tracer — przewodnik krok po kroku

## Wprowadzenie: o co chodzi w tym projekcie

Ten projekt tworzy obraz trójwymiarowej sceny poprzez symulowanie losowych ścieżek światła. Dla jednego piksela kamera rzuca promień, następnie kod losowo wybiera punkt kolejnego odbicia i prowadzi światło aż do lampy, nieba albo aż ścieżka osiągnie limit głębokości. Powtarzanie tej operacji dla wielu próbek pozwala przybliżyć, ile światła faktycznie dociera do oka. Symulacja nie zna od razu całego obrazu — „rysuje” go statystycznie: każda próba może być tylko częściowo trafna. Dopiero uśrednienie wielu prób tworzy stabilny, coraz mniej ziarnisty wynik.

Poniższy rysunek pokazuje przepływ danych w implementacji:

```text
Piksel (x, y)
    |
    | losowe miejsce wewnątrz piksela
    v
Promień kamery + losowa długość fali lambda
    |
    | przecięcie geometrii
    v
Embree znajduje trójkąt, punkt i normalną
    |
    +--> trafienie emisyjne / światła -> dodanie emisji
    |
    +--> powierzchnia matowa -> losowe odbicie
    |                         -> albedo i nośnik wagi
    |
    +--> pustka / niebo -> kolor środowiska
    |
    v
Radiancja jedno-falowa --> CIE XYZ --> linear sRGB
                                |
                                v
                        ekspozycja / Reinhard
                                |
                                v
                           gamma sRGB
                                |
                                v
                         bufor RGBA 320 x 240
                                |
                                v
                       tekstura i okno OpenGL
```

Monte Carlo — nazwa techniki przybliżania całek przez losowe próby — to główny mechanizm całego renderera. Zamiast sumować wszystkie możliwe kierunki odbicia, losujemy próbki i wagowo szacujemy ich wkład.

## 1. Zaczynamy od liczb i geometrii

### 1.1 Optyka widzialna i długość fali

Światło widzialne nie musi być reprezentowane tylko przez trzy liczby RGB. Kolor przychodzi z rozkładu energii w różnych częstotliwościach; renderer śledzi jedną fizyczną wartość naraz: długość fali $\lambda$, mierzoną w nanometrach. Dzięki temu różne spektra emiterów, powierzchni i fosforów mogą być wprost reprezentowane jako funkcje fali.

Implementacja ogranicza symulację do widma od 360 do 830 nm.

$$
\lambda_{\min}=360\ \mathrm{nm},
\qquad
\lambda_{\max}=830\ \mathrm{nm}
$$

Tutaj $\lambda$ oznacza długość fali, a „nm” to nanometr, czyli $10^{-9}$ metra. Górna i dolna granica definiują wszystkie widmowe tablice i całki tego renderera.

Na tej zasadzie zwykła barwa nie jest już trójką $(R,G,B)$ wewnątrz ścieżki; śledzona wartość to np. $520\ \mathrm{nm}$ dla jednej losowej próby światła.

> **W kodzie:** stałe `visibleWavelengthMinNm` i `visibleWavelengthMaxNm` są zdefiniowane w [`include/spectral.h:13-14`](/home/pc/path-tracer/include/spectral.h#L13-L14). Jako kroki 1 nm są używane przy całkowaniu i CIE w [`include/spectral.h:78-91`](/home/pc/path-tracer/include/spectral.h#L78-L91), [`include/spectral.h:192-207`](/home/pc/path-tracer/include/spectral.h#L192-L207) oraz przy próbkowaniu widma w [`include/spectral.h:130-166`](/home/pc/path-tracer/include/spectral.h#L130-L166).

### 1.2 Promień i odległości

Promień można sobie wyobrazić jako strzałkę zaczynającą się w punkcie kamery albo na powierzchni. Mówiąc matematycznie, poruszanie się po promieniu polega na dodawaniu do jego początku kierunku pomnożonego przez odległość.

$$
\mathbf r(t)=\mathbf o+t\mathbf d
$$

`o` jest punktem początku, `d` kierunkiem, a `t` odległością od początku. Wartości spoza przedziału nie są rozważane.

```text
t_near = 0.001 m
t_far  = 1000 m w kamerze
```

`t_near` nie jest „grubością ściany”. Chroni przed błędami punktów zmiennoprzecinkowych: po odbiciu od ściany nowy promień może mieć początek bardzo blisko, ale nieidealnie na niej. Bez odcięcia mogłoby natychmiast ponownie trafić tę samą powierzchnię i stworzyć ciemne plamy zwane *shadow acne*. Z kolei `t_far` mówi silnikowi geometrii, jak daleko jeszcze ma szukać przecięcia.

> **W kodzie:** struktura promienia i pola `tnear`, `tfar` są w [`include/math_types.h:125-130`](/home/pc/path-tracer/include/math_types.h#L125-L130). Kamera tworzy promienie z `tnear = 0.001f` i `tfar = 1000.0f` w [`include/camera.h:35-41`](/home/pc/path-tracer/include/camera.h#L35-L41).

### 1.3 Losowość powtarzalna

Do wyników potrzebne są liczby losowe, ale programowe losowanie ma dawać takie same obrazy przy tym samym stanie. Dlatego każdy piksel dostaje własny generator oparty na `std::mt19937`. Różne piksele i próby są więc rozdzielone, a nie losowane ze wspólnego niekontrolowanego strumienia.

Pierwszy krok tworzy 64-bitowy seed z pozycji piksela i numeru próby:

$$
\begin{aligned}
s &= s\oplus(s\gg30), &
s &= s\,\times\mathit{0xbf58476d1ce4e5b9},\\
s &= s\oplus(s\gg27), &
s &= s\,\times\mathit{0x94d049bb133111eb},\\
s &= s\oplus(s\gg31).
\end{aligned}
$$

Tutaj $\oplus$ oznacza XOR, czyli różnicę bitową, a $\gg n$ przesunięcie bitów w prawo o $n$ pozycji. Stałe są mnożnikami w mieszaniu bitów; nie są fizycznymi parametrami sceny.

Pojedyncza liczba w przedziale $[0,1)$ jest wygenerowana przez `std::uniform_real_distribution<float>(0,1)`. W kodzie zapisuje się to jako

$$
u\sim U(0,1),
$$

co czytamy: `u` jest losowane z rozkładu równomiernego od zera do jedynki.

> **W kodzie:** generowanie seeda i generatory są w [`include/pathtracer.h:60-83`](/home/pc/path-tracer/include/pathtracer.h#L60-L83). Funkcja `generateFloat` znajduje się w [`include/pathtracer.h:213-217`](/home/pc/path-tracer/include/pathtracer.h#L213-L217).

## 2. Jak śledzić i losować kolor widmowy

### 2.1 Widmo jako stała albo lista punktów

Żeby opisany program znal wartości każdej długości fali, potrzebuje widma. `SpectralDistribution` pozwala zapisać widmo na dwa sposoby: jedna stała wartość dla całego widma albo lista punktów z odpowiadającymi im wartościami.

Między dwoma punktami renderer nie losuje dodatkowej tabeli i nie robi skomplikowanej krzywej. Używa prostej interpolacji liniowej, która przypomina proste odcinki łączące kolejne punkty wykresu.

$$
a=\frac{\lambda-\lambda_0}{\lambda_1-\lambda_0},
\qquad
S(\lambda)=(1-a)v_0+a v_1
$$

`S(lambda)` jest wartością widma, `lambda0` i `lambda1` są sąsiednimi długościami fali, `v0` i `v1` ich wartościami, a `a` liczbą od 0 do 1 pokazującą pozycję pomiędzy nimi. Poza podaną listą kod zwraca pierwszy albo ostatni punkt, więc końce nie są ekstrapolowane nową krzywą.

> **W kodzie:** klasa i interpolacja są w [`include/spectral.h:19-60`](/home/pc/path-tracer/include/spectral.h#L19-L60). Właściwość stałych widm znajduje się w konstruktorze i metodzie `evaluate`.

### 2.2 Monte Carlo i gęstość prawdopodobieństwa

Najpierw warto zrozumieć problem: cały widok powinien być średnią po nieskończenie wielu kierunkach i falach. Monte Carlo przybliża tę średnią przez losowe próby. Gdy losowanie nie jest równomierne, każda próba musi zostać odpowiednio przeskalowana.

PDF — gęstość prawdopodobieństwa (*probability density function*) — mówi, jak prawdopodobne są wartości w otoczeniu danego $\lambda$. Nie jest to wartość procentowa ani RGB. PDF 0.002 nm$^{-1}$ oznacza jedynie inną jednostkę i należy je interpretować razem z przedziałem długości.

Dla widma `S(lambda)` najpierw liczymy pole pod krzywą:

$$
Z=\int_{360}^{830}S(\lambda)\,d\lambda
$$

`Z` normalizuje rozkład. Następnie PDF wynosi:

$$
p(\lambda)=\frac{S(\lambda)}{Z}
$$

Próbkę wybiera się przez dystrybuantę CDF. CDF — dystrybuanta (*cumulative distribution function*) — to pole pod widmem od 360 nm aż do bieżącego $\lambda$:

$$
\mathrm{CDF}_S(\lambda)
=\int_{360}^{\lambda}S(\lambda')\,d\lambda'
$$

Losujemy $u\sim U(0,Z)$ i znajdujemy najmniejszą długość fali, dla której CDF osiąga `u`. Widma o większej energii mają większe szanse na wylosowanie.

> **W kodzie:** całka 1 nm i próbkowanie widma są w [`include/spectral.h:78-91`](/home/pc/path-tracer/include/spectral.h#L78-L91) oraz [`include/spectral.h:130-166`](/home/pc/path-tracer/include/spectral.h#L130-L166). Zwrócony `WavelengthSample` zawiera `wavelengthNm` i `pdfPerNm`.

### 2.3 Pierwsza fala ścieżki jest losowana równomiernie

Na wejściu ścieżki kod nie zna jeszcze rozkładu światła ani powierzchni. Aby tego nie uprzywilejowywać, losuje długość fali równomiernie z całego widma:

$$
\lambda=\lambda_{\min}+u(\lambda_{\max}-\lambda_{\min}),
\qquad
u\sim U(0,1)
$$

Każdy przedział o tej samej szerokości ma taką samą szansę. Ponieważ zakres ma 830-360=470 nm, PDF wynosi:

$$
p_\lambda=\frac1{470}\ \mathrm{nm}^{-1}
$$

Dla np. $u=0.5$ mamy $\lambda=360+0.5\cdot470=595$ nm. Górny koniec jest minimalnie przesunięty tak, że 830 nm nie zostanie wylosowane jako dokładny float.

> **W kodzie:** `sampleVisibleWavelength` jest w [`include/spectral.h:11-26`](/home/pc/path-tracer/include/spectral.h#L11-L26), a aktywacja podczas pasażu znajduje się w [`include/pathtracer.h:84-99`](/home/pc/path-tracer/include/pathtracer.h#L84-L99).

## 3. Kamera i sceny: skąd biorą się promienie

### 3.1 Piksel do kierunku kamery

Najpierw piksel jest punktowany losowo wewnątrz swojego kwadratu. To oznacza, że przy wielu próbach każdy piksel działa jak mała soczewka zbierająca kierunki z drobnego obszaru ekranu.

Jeżeli piksel ma współrzędne całkowite $(x,y)$, a wewnętrzne liczby losowe to $\xi_1,\xi_2$, to generuje on:

$$
u=\frac{x+\xi_1}{W},
\qquad
v=\frac{y+\xi_2}{H}
$$

Tutaj $W$ i $H$ są szerokością i wysokością obrazu, a $u,v$ mieszczą się zwykle od zera do jedynki. Po nadaniu kierunkowi kamery współrzędnych horizontalnych i pionowych kod otrzymuje promień.

W demonstracji obraz ma 320 na 240 pikseli. Kamera liczy proporcję obrazu:

$$
\alpha=\frac{W}{H}=\frac{320}{240}=\frac43
$$

Współrzędna ekranu jest normalizowana tak, że środek to 0:

$$
s_x=(2u-1)\alpha,
\qquad
s_y=1-2v
$$

`sx` przesuwa punkt w lewo/prawo, a `sy` w górę/dół.

> **W kodzie:** generowanie promieni jest w [`include/camera.h:35-41`](/home/pc/path-tracer/include/camera.h#L35-L41). Rozmiary 320×240 i tworzenie kamery są w [`src/main.cpp:129-130`](/home/pc/path-tracer/src/main.cpp#L129-L130) i [`src/main.cpp:211-211`](/home/pc/path-tracer/src/main.cpp#L211-L211).

### 3.2 Embree i przecięcie trójkąta

Kod nie sprawdza naiwnej pętli po każdym trójkącie samej sceny. Geometria jest przekazywana bibliotece Embree, która jako biblioteka wysokiej wydajności znajduje przecięcia promieni z trójkątami.

Po trafieniu interesują nas: punkt uderzenia $\mathbf p$, identyfikator trójkąta i materiał. Normalna trójkąta określa, która strona jest zewnętrzna i w której półsferze szukać odbicia:

$$
\mathbf n=
\frac{(B-A)\times(C-A)}
{\|(B-A)\times(C-A)\|}
$$

`A`, `B`, `C` to wierzchołki trójkąta. Iloczyn wektorowy liczy kierunek prostopadły do jego płaszczyzny, a długość wektora go unormowuje do długości jeden. Punkt trafienia:

$$
\mathbf p=\mathbf o+t\mathbf d
$$

Jeżeli normalna patrzy w kierunku, z którego przychodzi promień, kod odwraca ją przeciwnym znakiem. Tym sposobem obsługuje materiał jako dwustronny hitter.

> **W kodzie:** przekazanie meshów jest w [`src/scene.cpp:76-107`](/home/pc/path-tracer/src/scene.cpp#L76-L107). Normalna i przecięcie są w [`src/scene.cpp:111-133`](/home/pc/path-tracer/src/scene.cpp#L111-L133) oraz [`src/scene.cpp:537-578`](/home/pc/path-tracer/src/scene.cpp#L537-L578).

### 3.3 ONB i odbicie wewnątrz półkuli

ONB — *Orthonormal Basis*, lokalny układ współrzędnych — zamienia kierunki globalne w układ związany z powierzchnią. Ma trzy prostopadłe, jednostkowe osie: normalną oraz dwie tangenty.

Funkcja najpierw wybiera pomocniczy kierunek `h`, który nie powinien być równoległy do normalnej. Następnie:

$$
\mathbf t=\operatorname{normalize}(\mathbf n\times\mathbf h),
\qquad
\mathbf b=\mathbf n\times\mathbf t
$$

`n` jest normalną, `t` tangentą, `b` bitangentą prostopadłą do obu. Ten układ pozwala losować kierunek względem płaszczyzny powierzchni zamiast względem osi świata.

Jeżeli mamy dwa losowe numery $r_1,r_2$, funkcja próbuje kierunek zgodny z prawem cosinusowym:

$$
\phi=2\pi r_1,\qquad r=\sqrt{r_2},\qquad z=\sqrt{1-r_2}
$$

$$
\mathbf d=
\mathbf t(r\cos\phi)
+\mathbf b(r\sin\phi)
+\mathbf n z
$$

W ten sposób kierunki bliskie normalnej są losowane częściej niż kierunki blisko poziomu.

> **W kodzie:** konstrukcja ONB i próbka półkuli są w [`include/math_types.h:133-157`](/home/pc/path-tracer/include/math_types.h#L133-L157).

## 4. Jak transportujemy światło po odbiciach

### 4.1 Równanie renderowania

Na poziomie jednej długości fali ścieżka światła spełnia ideę równania renderowania:

$$
L_o(\mathbf p,\omega_o,\lambda)
=L_e(\lambda)+
\int_{\Omega^+}
f_r(\mathbf p,\omega_i,\omega_o,\lambda)
L_i(\mathbf p,\omega_i,\lambda)
(\mathbf n\cdot\omega_i)\,d\omega_i
$$

`Lo` jest wychodzącą radiancją, czyli ilością światła widzianą z punktu. `Le` to emisja własna, `Li` radiancja przychodząca, `fr` funkcja odbicia, a iloczyn skalarny normalnej i kierunku $\mathbf n\cdot\omega_i$ mierzy skrócenie płaszczyzny pod kątem. Całka $\Omega^+$ oznacza półkulę ponad powierzchnią.

BRDF — *Bidirectional Reflectance Distribution Function* — opisuje, jaka część światła padającego z jednego kierunku zostaje odbita w drugi. W tym rendererze funkcja odbicia jest uproszczona do Lambertowskiego rozproszenia: powierzchnia rozprasza światło równomiernie po półkuli.

$$
f_r(\lambda)=\frac{A(\lambda)}{\pi}
$$

`A(lambda)` to albedo, czyli zdolność powierzchni do odbicia padającego światła, a $1/\pi$ normalizuje Lambertowską półkulę.

Przykład albedo: jeśli $A=0.8$, powierzchnia odbija w idealnym modelu osiemdziesiąt części setnych padającego światła. Nie jest to liczba zmieniana losowo — losowanie kierunku i mnożenie przez $A$ razem tworzą wagę ścieżki.

> **W kodzie:** emisja i składanie transportu są w [`include/pathtracer.h:479-679`](/home/pc/path-tracer/include/pathtracer.h#L479-L679). Albedo jest pobierane z widma w [`include/pathtracer.h:577-577`](/home/pc/path-tracer/include/pathtracer.h#L577-L577).

### 4.2 COS sampling i nośnik ścieżki

Jeżeli losujemy kierunek odbicia proporcjonalnie do cosinusa z normalną, PDF wynosi:

$$
p(\omega_i)=\frac{\mathbf n\cdot\omega_i}{\pi}
$$

PDF jest gęstością prawdopodobieństwa kierunku na półsferze. Dzięki temu Monte Carlo upraszcza się:

$$
\frac{f_r(\lambda)\cos\theta}{p(\omega)}
=
\frac{A(\lambda)/\pi\cdot\cos\theta}
{\cos\theta/\pi}
=A(\lambda)
$$

W praktyce po każdym odbiciu nośnik ścieżki — waga pokazująca, ile światła pozostało — mnoży się przez albedo:

$$
\beta_{\mathrm{nowy}}=T_{\mathrm{seg}}A(\lambda)\beta_{\mathrm{stary}}
$$

`T_seg` opisuje przejście przez ośrodek i może osłabić promień absorbującym medium.

> **W kodzie:** cosine hemisphere sampling jest w [`include/math_types.h:137-157`](/home/pc/path-tracer/include/math_types.h#L137-L157). Aktualizacja nośnika znajduje się w [`include/pathtracer.h:662-678`](/home/pc/path-tracer/include/pathtracer.h#L662-L678).

### 4.3 Oświecenie bezpośrednie i MIS

Losowanie tylko rozproszonych kierunków będzie miało duże szczęście, żeby trafiać małe światła. Dlatego kod osobno próbuje znaleźć źródło światła i prowadzi od powierzchni promień cienia. Jednocześnie każde emisje może być jeszcze trafione przypadkiem w losowanym kierunku.

To daje dwa sposoby próbkowania tego samego wkładu: BSDF i światło. *Importance Sampling* oznacza wzięcie większej liczby próbek z miejsc, które prawdopodobnie wnosić będą więcej światła.

MIS — *Multiple Importance Sampling* — łączy oba sposoby, aby nie liczyć ich dwa razy. Implementacja używa power heuristics, czyli heurystyki potęgowej:

$$
w_{\mathrm{BSDF}}
=
\frac{p_{\mathrm{BSDF}}^2}
{p_{\mathrm{BSDF}}^2+p_{\mathrm{light}}^2}
$$

`p_BSDF` i `p_light` to gęstości dwóch sposobów wyboru tej samej ścieżki. Kwadraty silniej przycinają sposób, który ma znacznie większy PDF i prawdopodobnie gorsze dopasowanie.

Direct lighting dla powierzchni ma pochodną:

$$
L_{\mathrm{direct}}
=
A(\lambda)L_e(\lambda)
\frac{\cos\theta_s\cos\theta_l}
{\pi d^2 p_A}
w_{\mathrm{MIS}}T_{\mathrm{ext}}
$$

`Le` jest emisją światła, `theta_s` kątem między normalną powierzchni a kierunkiem światła, `theta_l` kątem normalnej światła, `d` odległością, `p_A` gęstością obszaru światła, a $T_\mathrm{ext}$ tłumieniem w ośrodku.

> **W kodzie:** power heuristic i direct lighting są w [`include/pathtracer.h:219-232`](/home/pc/path-tracer/include/pathtracer.h#L219-L232) oraz [`include/pathtracer.h:602-640`](/home/pc/path-tracer/include/pathtracer.h#L602-L640). Próba światła i barycentryczny wybór trójkąta są w [`src/scene.cpp:599-645`](/home/pc/path-tracer/src/scene.cpp#L599-L645).

### 4.4 Nośnik i ośrodek jednorodny

Jeśli w przestrzeni istnieje ośrodek z absorbującymi i rozpraszającymi cząstkami, promień traci część światła na drodze. Absorpcyjna transmittancja odległości `t` wynosi:

$$
T_{\mathrm{abs}}=e^{-\sigma_a t}
$$

`sigma_a` jest współczynnikiem absorpcji na metr, `t` odległością w metrach, a $e$ podstawą logarytmu naturalnego. Im większy iloczyn $\sigma_a t$, tym mniej światła dochodzi.

Jeżeli ośrodek rozprasza, odległość do rozproszenia może być losowana wykładniczo:

$$
t_s=-\frac{\ln(1-u)}{\sigma_s},
\qquad u\sim U(0,1)
$$

`sigma_s` jest współczynnikiem rozproszenia. Rozproszenie izotropowe wybiera kierunki jednostajne po pełnej sferze.

W tej demonstracji $\sigma_a=\sigma_s=0$ i indeks 1.0, więc ośrodek praktycznie nie zmienia transportu.

> **W kodzie:** próba rozproszenia i transmittancja są w [`include/pathtracer.h:345-425`](/home/pc/path-tracer/include/pathtracer.h#L345-L425). Defaultowe właściwości medium są w [`include/scene.h:69-81`](/home/pc/path-tracer/include/scene.h#L69-L81).

## 5. Zakończenie ścieżki i liczenie obrazu

### 5.1 Maksymalna głębokość i niebo

Każde odbicie daje kolejną głębokość. Kod nie używa Russian Roulette, czyli losowego kończenia długich ścieżek według progu. Zamiast tego zatrzymuje się ostro:

$$
\mathrm{depth}\ge\mathrm{maxDepth}\Rightarrow0
$$

`maxDepth=3` w workerze oznacza, że ścieżka może rozpocząć się na głębokości zero i wykonywać kolejne odbicia dla głębokości 1 i 2. Przy próbie głębokości 3 zwrócenie 0 zatrzymuje dalsze rozgałęzienia.

Gdy promień nie trafia sceny, renderer zwraca gradient nieba:

$$
L_{\mathrm{sky}}
=
I_{\mathrm{env}}S(\lambda)
\left[0.85(1-s)+0.35s\right],
\qquad
s=\frac12(d_y+1)
$$

`I_env` jest intensywnością, `S(lambda)` widmem nieba, `d_y` składową pionową kierunku normalnego. Gdy promień patrzy poziomo, $s\approx0.5$.

> **W kodzie:** warunek głębokości i niebo są w [`include/pathtracer.h:479-506`](/home/pc/path-tracer/include/pathtracer.h#L479-L506). Worker przekazuje 3 jako `maxDepth` w [`src/render_worker.cpp:113-115`](/home/pc/path-tracer/src/render_worker.cpp#L113-L115).

### 5.2 Jednofalowa estymacja CIE XYZ

Po wybraniu jednej długości fali każda ścieżka daje skalar radiancji. Trzeba przeliczyć ten skalar na XYZ — standard trójskładnikowy opisania barwy — aby poznać wrażenie koloru.

Najpierw aproksymacja 1931 CIE: zamiast tabeli kod reprezentuje trzy funkcje dopasowania barw jako sumę asymetrycznych gaussów. Gauss jest krzywą dzwonową:

$$
G(\lambda;\mu,\sigma_L,\sigma_R)
=
\exp\left[-\frac12
\left((\lambda-\mu)\sigma_\ell\right)^2\right]
$$

$$
\sigma_\ell=
\begin{cases}
\sigma_L,&\lambda<\mu\\
\sigma_R,&\lambda\ge\mu
\end{cases}
$$

`mu` jest środkiem krzywej, `sigmaL` jej lewą szerokością, `sigmaR` prawą szerokością. Kod przyjmuje odwrotność podanej szerokości, np. $\sigma_\ell=1/37.9$.

Współczynniki są zapisane dla trzech odpowiedzi:

$$
\begin{aligned}
\bar x(\lambda)&=
1.056G(599.8,37.9^{-1},31.0^{-1})
+0.362G(442.0,16.0^{-1},26.7^{-1})
-0.065G(501.1,20.4^{-1},26.2^{-1}),\\
\bar y(\lambda)&=
0.821G(568.8,46.9^{-1},40.5^{-1})
+0.286G(530.9,16.3^{-1},31.1^{-1}),\\
\bar z(\lambda)&=
1.217G(437.0,11.8^{-1},36.0^{-1})
+0.681G(459.0,26.0^{-1},13.8^{-1})
\end{aligned}
$$

Ujemny ułamek składnika x jest obcinany do zera. Całkę luminancji i odpowiedzi liczy się po dyskretnym widmie:

$$
\mathbf Y_{\mathrm{int}}
=
\int_{360}^{830}\bar y(\lambda)\,d\lambda
$$

W praktyce implementacja traktuje krok 1 nm jako mały prostokąt i dodaje połowę wagi na obu końcach, $360$ i $830$ nm.

Przykład dla $\lambda=520$ nm: współczynniki przed normalizacją wynoszą około $(0.0700,0.7065,0.0854)$. Po podzieleniu przez całkę `Y_int` około $106.922$, odpowiadający wynik o skali jednego piksela ma około:

$$
(0.000655,\;0.006608,\;0.000798)
$$

To nie jest gotowy RGB — jest to jeden oszacowany wkład detektora CIE.

> **W kodzie:** funkcje CIE i ich całka są w [`include/spectral.h:175-207`](/home/pc/path-tracer/include/spectral.h#L175-L207).

### 5.3 Korekta Monte Carlo przez PDF

Gdy losowaliśmy długość fali z PDF $p_\lambda$, każdą próbkę trzeba podzielić przez jej PDF. Bez tego zielony pik wzrostu prawdopodobieństwa dodawałby nieproporcjonalnie dużo światła.

Dla jednej próby:

$$
\widehat{\mathrm{XYZ}}
=
\frac{L_\lambda}{p_\lambda}
\frac{
(\bar x,\bar y,\bar z)
}{
Y_{\mathrm{int}}
}
$$

`L_lambda` jest radiancją widmową dla ścieżki. `p_lambda` jest gęstością próbkowania tej długości fali. Iloraz $L/p$ kompensuje rzadkość losowania.

Dla początkowego losowania równomiernego $p_\lambda=1/470$, więc $\lambda$ jako pierwsza próbka jest mnożona przez 470. Przykład: jeżeli ścieżka daje $L_\lambda=0.02$ przy $520$ nm i $p_\lambda=1/470$, to wkład wynosi:

$$
\frac{0.02}{1/470}=9.4
$$

w odpowiedzi na jednoprzedziałowym skorygowanym estimatorze, przed normalizacją przez detektor CIE i uśrednieniem.

> **W kodzie:** obliczenie jest w [`include/spectral.h:211-221`](/home/pc/path-tracer/include/spectral.h#L211-L221). W tym miejscu są też odrzucane złe lub ujemne radiancje i PDF.

### 5.4 XYZ → linear sRGB

XYZ jest przestrzenią pomiarową barwy, ale ekran odbiera wartości z innej trójki: RGB. Przekształcenie jest macierzowe:

$$
\begin{bmatrix}R\\G\\B\end{bmatrix}
=
\begin{bmatrix}
3.2406&-1.5372&-0.4986\\
-0.9689&1.8758&0.0415\\
0.0557&-0.2040&1.0570
\end{bmatrix}
\begin{bmatrix}X\\Y\\Z\end{bmatrix}
$$

Zaczyna się od wartości liniowych, bez gamma. Macierz ma przybliżony zakres BT.709/sRGB i nie wykonuje pełnej adaptacji chromatycznej D65.

> **W kodzie:** macierz jest w [`include/spectral.h:223-229`](/home/pc/path-tracer/include/spectral.h#L223-L229).

## 6. Ekspozycja, tone mapping i gamma

### 6.1 Uśrednianie wyników

Po każdej próbie jeden piksel otrzymuje nowy wektor XYZ. Bufor kumuluje te wartości. Gdy jest `N` próbek, średnia wynosi:

$$
\overline{\mathrm{XYZ}}_N
=
\frac1N\sum_{i=1}^{N}\mathrm{XYZ}_i
$$

Początkowy obraz może być ziarnisty, bo jedna próba losuje jedną lub kilka ścieżek. Z każdą nową próbą średnia obejmuje większy rozkład losowy i staje się stabilniejsza.

> **W kodzie:** tablica `accumulationBuffer` i dzielenie przez `currentSample` są w [`include/pathtracer.h:60-107`](/home/pc/path-tracer/include/pathtracer.h#L60-L107).

### 6.2 Ekspozycja EV i Reinhard

Ekspozycja zmienia jasność obrazu, zanim zostanie wyświetlony. EV — *Exposure Value* — to liczba półkroków dwu-progowych jasności:

$$
s=2^{EV}
$$

Przy EV=+2.5 mnożnik wynosi $2^{2.5}=5.65685$.

Tone mapping Reinharda ogranicza duże, liniowe wartości bez odcinania wszystkiego ponad 1. Reinhard jednego kanału:

$$
R_{\mathrm{exp}}=sR,
\qquad
R'=\frac{R_{\mathrm{exp}}}{1+R_{\mathrm{exp}}}
$$

Przykład przy EV=+2.5:

| wejściowe R | po ekspozycji $R_\mathrm{exp}$ | po Reinhardzie |
|---:|---:|---:|
| 0.25 | 1.4142 | 0.5858 |
| 1.00 | 5.6569 | 0.8498 |
| 4.00 | 22.6274 | 0.9577 |

Mały kanał staje się 0.5858, a bardzo jasny 4 staje się 0.9577. Obraz nie osiąga nieskończoności i nie staje się nagle biały.

EV jest ograniczone do przedziału $[-16,16]$, co chroni przed przepełnieniem i niedozwoloną wartością `pow`.

> **W kodzie:** ekspozycja i Reinhard są w [`include/pathtracer.h:108-114`](/home/pc/path-tracer/include/pathtracer.h#L108-L114) oraz walidacja w [`include/pathtracer.h:165-170`](/home/pc/path-tracer/include/pathtracer.h#L165-L170). Worker podejmuje te same ograniczenia w [`src/render_worker.cpp:44-51`](/home/pc/path-tracer/src/render_worker.cpp#L44-L51).

### 6.3 Gamma sRGB

Monitory nie przejawiają jasności liniowo: małe różnice intensywności wymagają innego zapisu niż duże. Gamma sRGB — odwrotna transformacja percepcyjna — zamienia liniowy zakres na zakodowaną wartość bliższą ludzkiej wrażliwości.

$$
C_{\mathrm{sRGB}}=
\begin{cases}
12.92C,&C\le0.0031308\\
1.055C^{1/2.4}-0.055,&C>0.0031308
\end{cases}
$$

`C` musi być liniowym kanałem przed gamma. Po transformacji jest ograniczany do $[0,1]$, mnożony przez 255 i zapisany jako 8-bitowy bajt. Jeśli $C=0.25$, dolny wynik potęgi wynosi $1.055\cdot0.25^{1/2.4}-0.055$, około 0.537; w 8 bitach daje to około 137/255.

> **W kodzie:** `linearToSrgb` jest w [`include/spectral.h:231-239`](/home/pc/path-tracer/include/spectral.h#L231-L239). Konwersja na RGBA jest w [`include/pathtracer.h:115-128`](/home/pc/path-tracer/include/pathtracer.h#L115-L128).

## 7. Jak wszystko działa razem w czasie

RenderWorker uruchamia 3 pełne pasy dla ekranu. Pojedynczy pas wykonuje dla każdego piksela losowanie pozycji, promień kamery i długość fali. Wszystko jest równoległe w wierszach przez `tbb::parallel_for`.

Po trzech próbach bufor jest publikowany jako obraz 320×240. Interfejs wykorzystuje 1/30 s jako interwał renderowania:

$$
\Delta t_\mathrm{render}=\frac1{30}\ \mathrm{s}
\approx33.3\ \mathrm{ms}
$$

Cykl aktualizacji fosforu również działa co 1/30 s. Gdy użytkownik zmienia kamerę lub ekspozycję, bufor i licznik próbek są resetowane i nowe pasy zaczynają od nowa.

> **W kodzie:** pasy i bufor są w [`include/pathtracer.h:84-128`](/home/pc/path-tracer/include/pathtracer.h#L84-L128). Pętla workerów jest w [`src/render_worker.cpp:63-127`](/home/pc/path-tracer/src/render_worker.cpp#L63-L127), a 1/30 s w [`include/render_worker.h:27-27`](/home/pc/path-tracer/include/render_worker.h#L27-L27).

Okno GLFW odbiera zdarzenia, przenosi kamerę i kopiuje opublikowany bufor do tekstury OpenGL. GPU wykonuje tylko prezentację obrazu i nie prowadzi ścieżek — jest nośnikiem wyświetlanego obrazu, nie głównym silnikiem transportu światła.

> **W kodzie:** prezentacja i pętla zdarzeń są w [`src/main.cpp:242-299`](/home/pc/path-tracer/src/main.cpp#L242-L299).

## 8. Wszystkie kluczowe parametry i uproszczenia

### Parametry demonstracji

| Element | Wartość w kodzie |
|---|---:|
| Widmo widzialne | 360–830 nm |
| Rozmiar obrazu | 320×240 pikseli |
| Maksymalna głębokość ścieżki | 3 |
| Interwał aktualizacji/produkcji | 1/30 s |
| Liczba pasów na publikację | 3 |
| `t_near` promienia | 0.001 m |
| `t_far` kamery | 1000 m |
| Jedyne medium demonstracyjne | $\sigma_a=\sigma_s=0$, indeks 1.0 |

### Uproszczenia fizyczne i implementacyjne

| Obszar | Co jest uproszczone |
|---|---|
| Materiały | Tylko Lambertowskie albedo oraz opcjonalny fosfor; brak lustra, szkła i zaawansowanych BRDF |
| Widmo | Jedna długość fali w każdej ścieżce; brak czerwonego przemieszczenia fluorescencji i pełnej redystrybucji widma |
| CIE | Funkcje dopasowania są aproksymacją gaussowską CIE 1931, a nie odczytem oficjalnej tabeli |
| Kolor | Macierz XYZ→linear sRGB jest przybliżeniem 3×3; brak pełnego zarządzania D65 i transformacji chromatycznych |
| Oświetlenie | Niewielki model emisji i bezpośrednie próbkowanie oświetlenia; bez pełnej akceleracji wielu źródeł |
| Ośrodek | Jednorodne współczynniki absorpcji i rozpraszania; brak zmienności w przestrzeni i zmiany kierunku według fal |
| Niebo | Gradient i widmo środowiska, bez realnego mapowania środowiskowego HDR |
| Próbkowanie | Brak Russian Roulette; zakończenie następuje jedynie po osiągnięciu limitu głębokości |
| Główne GPU | GPU jest używane do prezentacji; główny transport i przecięcia działają CPU |
| Polaryzacja i pola | Brak polaryzacji, absorpcji zależnej od stanu i innych efektów falowych |

Najbardziej dokładny pogląd na implementację jest w kodzie. Wzory opisane tutaj są etykietami dla tych samych operacji, nie pełnym opisem fizyki transportu światła.
