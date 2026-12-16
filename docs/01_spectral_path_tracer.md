# Spektralny path tracer — teoria i implementacja

## 1. Fundamenty: stałe, typy i układ reprezentacji

### 1.1 Stałe widma i podstawowe jednostki

Renderer działa na fali widzialnej w zakresie

$$
\lambda_{\min}=360\ \mathrm{nm},\qquad \lambda_{\max}=830\ \mathrm{nm}.
$$

**Implementacja:** zakres jest zadeklarowany przez `visibleWavelengthMinNm` i `visibleWavelengthMaxNm` w `include/spectral.h:11-12`; wartości są używane przy integracji, próbkowaniu i całkowaniu funkcji barw. Numeryczna dyskretyzacja wielu całek ma krok 1 nm: `include/spectral.h:96-104, 130-131, 188-193, 200-201`; analogiczne kroki 1 nm występują w `src/scene.cpp:14-26, 30-38`.

Stała $t_{\mathrm{near}}=10^{-3}$ m i promień bezwzględny $t_{\mathrm{far}}=10^8$ m są granicami ray/embree. $t_{\mathrm{near}}$ zapobiega samozakryciu po przesunięciu punktu odbicia, a $t_{\mathrm{far}}$ jest nieskończonością numeryczną dla sceny. **Implementacja:** `include/math_types.h:125-130`; kamera przekazuje własne granice 0.001 m i 1000 m w `include/camera.h:41`.

Stała $\pi=3.14159265359$ jest używana jako stała lokalna przy całkowaniu BRDF i sferze; inna reprezentacja, 64-bitowa, występuje w fizycznej integracji sceny. **Implementacja:** `include/math_types.h:146-147`, `include/pathtracer.h:343, 439-442, 589-590`, `src/scene.cpp:12, 14-38`.

### 1.2 Typy geometryczne i wektory

Kod reprezentuje 2-składnikowy punkt tekstur/fragmentu przez `Vec2f`, a RGB, XYZ i pozycje przez `Vec3f`; operacje składowe są zdefiniowane jawnie. `Index3` przechowuje indeksy trójkąta. **Implementacja:** `include/math_types.h:8-50, 52-123`.

Iloczyn skalarny i wektorowy używane przez ONB i prawo cosinusowe to

$$
\mathbf a\cdot\mathbf b=a_xb_x+a_yb_y+a_zb_z,\qquad
\mathbf a\times\mathbf b=(a_yb_z-a_zb_y,\ a_zb_x-a_xb_z,\ a_xb_y-a_yb_x).
$$

**Implementacja:** `dot` i `cross` w `include/math_types.h:94-123`. `length` i `normalize` realizują odpowiednio $\lVert\mathbf v\rVert=\sqrt{\mathbf v\cdot\mathbf v}$ i $\mathbf v/\lVert\mathbf v\rVert$ w `include/math_types.h:107-112`.

Promień jest parą

$$
\mathbf r(t)=\mathbf o+t\mathbf d,\qquad t\in[t_{\mathrm{near}},t_{\mathrm{far}}],
$$

**Implementacja:** struktura `Ray` i pola `origin`, `direction`, `tnear`, `tfar` w `include/math_types.h:125-130`.

### 1.3 Generator liczb losowych

Każdy piksel i próbka mają własny `std::mt19937`; seed powstaje z indeksu piksela i numeru próby przez mieszanie 64-bitowe:

$$
s=(s\oplus(s\gg30))\,\times\mathit{0xbf58476d1ce4e5b9},
\quad s=(s\oplus(s\gg27))\,\times\mathit{0x94d049bb133111eb},
\quad s=(s\oplus(s\gg31)).
$$

**Implementacja:** `include/pathtracer.h:60-83`. Początkowe $s$ zawiera `y*width+x+1` oraz `currentSample*0x9e3779b97f4a7c15`; to jest separowalny generator pseudolosowy per-pixel, a nie wielowątkowy wspólny RNG.

Pojedyncza zmienna losowa jest generowana przez `std::uniform_real_distribution<float>(0,1)`. **Implementacja:** `PathTracer::generateFloat` w `include/pathtracer.h:213-217`; wybór pikselowy i próbkowanie widma również używają bezpośrednio tego rozkładu w `include/pathtracer.h:84-99` i `include/spectral.h:15-26`.

Stałe mieszania są standardowymi splitmix-like stałymi 64-bitowymi; zapewniają powtarzalne rozróżnienie seedów, ale nie są gwarancją kryptograficznego losowania ani formalnie niezależnymi strumieniami analizowymi.

## 2. Widmo dyskretne i próbkowanie długości fali

### 2.1 `SpectralDistribution`

`SpectralDistribution` przechowuje albo stałą wartość, albo uporządkowane punkty `(wavelengthNm, value)`. Punkty muszą mieć skończoną, ściśle rosnącą długość fali i nieujemną wartość. **Implementacja:** `include/spectral.h:19-60, 125-138`.

Dla dowolnego $\lambda$ pomiędzy sąsiadami $(\lambda_0,v_0)$ i $(\lambda_1,v_1)$:

$$
a=\frac{\lambda-\lambda_0}{\lambda_1-\lambda_0},
\qquad
S(\lambda)=(1-a)v_0+a v_1.
$$

**Implementacja:** `SpectralDistribution::evaluate` w `include/spectral.h:42-60`. Poza zakresem `evaluate` zwraca wartość pierwszego lub ostatniego punktu, co jest ekstrapolacją krokową do końców, a nie pełnym modelowaniem widma poza listą: `include/spectral.h:46-60`. Dla widma stałego pozostaje `constant`: `include/spectral.h:20-23, 125-138`.

Numerczne całkowanie widzialne wykorzystuje trapezy 1 nm:

$$
I=\sum_{\lambda=360}^{830}S(\lambda)\,w_\lambda\,1\ \mathrm{nm},
\qquad
w_\lambda=
\begin{cases}
0.5,&\lambda=360\text{ lub }830\\
1,&\text{pozostałe}.
\end{cases}
$$

**Implementacja:** `SpectralDistribution::integrateVisible` w `include/spectral.h:78-91`. Ta sama metoda trapezowa jest powtórzona w `integrateSpectrum` w `src/scene.cpp:14-26`.

### 2.2 Losowanie $\lambda$ i jego PDF

Dla rozkładu widmowego $S$ kod liczy $Z=\int_{360}^{830}S(\lambda)d\lambda$ i losuje

$$
u\sim U(0,Z),\qquad
\mathrm{CDF}_S(\lambda)=\int_{360}^{\lambda}S(\lambda')d\lambda',
\qquad
\lambda=\min\{\lambda:\mathrm{CDF}_S(\lambda)\ge u\}.
$$

**Implementacja:** normalizacja i próba celu w `sampleSpectralWavelength`, `include/spectral.h:130-166`; CDF jest budowane pętlą kumulacyjną po 1 nm. Zwracana PDF to

$$
p(\lambda)=\frac{S(\lambda)}{Z},\qquad Z=\int_{360}^{830}S(\lambda)d\lambda.
$$

**Implementacja:** `include/spectral.h:158-166`. Próbka widmowa jest opisana przez `WavelengthSample{wavelengthNm,pdfPerNm}` w `include/spectral.h:13-17, 130-166`.

Początkowy próbkowanie ścieżki nie używa widma przedmiotu ani środowiska: losuje $\lambda$ równomiernie.

$$
u\sim U(0,1),\quad
\lambda=\lambda_{\min}+u(\lambda_{\max}-\lambda_{\min}),\quad
p_\lambda=\frac{1}{\lambda_{\max}-\lambda_{\min}}
=\frac1{470}\ \mathrm{nm}^{-1}.
$$

**Implementacja:** `sampleVisibleWavelength` w `include/spectral.h:11-26`; aktywacja w `renderPass` w `include/pathtracer.h:84-99`. Górny koniec jest ściśnięty przez `nextafter(830,360)`, więc nie ma wybierania dokładnie $830$ nm w formacie float: `include/spectral.h:11-26`.

## 3. Kolorymetria i końcowy zapis obrazu

### 3.1 Przybliżone dopasowania barw CIE 1931

Kod nie ładuje tabel CIE. Każdą funkcję dopasowania aproksymuje sumą asymetrycznych gaussów:

$$
G(\lambda;\mu,\sigma_L,\sigma_R)
=\exp\left[-\frac12(\lambda-\mu)^2\sigma_\ell^2\right],
\quad
\sigma_\ell=
\begin{cases}
\sigma_L,&\lambda<\mu\\
\sigma_R,&\lambda\ge\mu.
\end{cases}
$$

**Implementacja:** lambda `gaussian` w `cie1931ColorMatching`, `include/spectral.h:175-180`.

Składniki są

$$
\begin{aligned}
\bar x(\lambda)&=1.056G(599.8,37.9^{-1},31.0^{-1})
+0.362G(442.0,16.0^{-1},26.7^{-1})
-0.065G(501.1,20.4^{-1},26.2^{-1}),\\
\bar y(\lambda)&=0.821G(568.8,46.9^{-1},40.5^{-1})
+0.286G(530.9,16.3^{-1},31.1^{-1}),\\
\bar z(\lambda)&=1.217G(437.0,11.8^{-1},36.0^{-1})
+0.681G(459.0,26.0^{-1},13.8^{-1}),
\end{aligned}
$$

a ujemne fragmenty $\bar x$ są obcinane do zera. **Implementacja:** współczynniki i środki/szerokości w `include/spectral.h:183-190`. Zastosowane szerokości są odwrotnościami liczb 37.9, 31.0 itd. ze względu na implementację `scaled=(lambda-mean)*width`.

Całka filtru luminancji i odpowiedzi XYZ:

$$
Y_{\mathrm{int}}=\int_{360}^{830}\bar y(\lambda)d\lambda,\qquad
\frac{\bar x,\bar y,\bar z}{Y_{\mathrm{int}}}.
$$

**Implementacja:** `cie1931IntegratedResponse` z krokiem 1 nm i wagami końców w `include/spectral.h:192-207`.

### 3.2 Jednofalowa estymacja $\mathrm{XYZ}$

Dla Monte Carlo z losowaniem widma o gęstości $p_\lambda$ i radiancji mono $L_\lambda$:

$$
\widehat{\mathrm{XYZ}}
=
\frac{L_\lambda}{p_\lambda}
\frac{\left(\bar x(\lambda),\bar y(\lambda),\bar z(\lambda)\right)}
{Y_{\mathrm{int}}}.
$$

**Implementacja:** `spectralRadianceToXYZ`, `include/spectral.h:211-221`; podmienny wynik jest dokładnie mnożony przez `radiancePerNm/pdfPerNm`. Jeśli początkowo losowano równomiernie, mnożnik wynosi $470\,L_\lambda$, co kompensuje jedną próbkę widmową. Walidacja odrzuca niemianowane/ujemne PDF i radiancję: `include/spectral.h:211-216`.

### 3.3 XYZ → linear sRGB

Przekształcenie jest macierzowe:

$$
\begin{bmatrix}R\\G\\B\end{bmatrix}
=
\begin{bmatrix}
3.2406&-1.5372&-0.4986\\
-0.9689&1.8758&0.0415\\
0.0557&-0.2040&1.0570
\end{bmatrix}
\begin{bmatrix}X\\Y\\Z\end{bmatrix}.
$$

**Implementacja:** `xyzToLinearSrgb` w `include/spectral.h:223-229`. Jest to przybliżenie macierzy BT.709/sRGB o współczynnikach zapisanych poniżej, bez pełnego zarządzania colorimetrycznym D65 i bez osobnej adaptacji chromatycznej.

### 3.4 Ekspozycja, Reinhard i gamma

Render agreguje XYZ po próbach:

$$
\widehat X_N=\frac1N\sum_{i=1}^{N}X_i,\quad
\widehat Y_N=\frac1N\sum_{i=1}^{N}Y_i,\quad
\widehat Z_N=\frac1N\sum_{i=1}^{N}Z_i.
$$

**Implementacja:** `accumulationBuffer[idx] += xyz` i dzielenie przez `currentSample` w `include/pathtracer.h:60-107`.

Skala ekspozycji EV wynosi

$$
s=2^{EV}.
$$

**Implementacja:** ograniczenie EV do $[-16,16]$ i ustawienie `exposureScale=pow(2,EV)` w `include/pathtracer.h:165-170` oraz identyczna walidacja w workerze `src/render_worker.cpp:44-51`.

Następnie stosowany jest Reinhard pojedynczego kanału:

$$
R'=\frac{R_\mathrm{exp}}{1+R_\mathrm{exp}},
\qquad R_\mathrm{exp}=2^{EV}R.
$$

**Implementacja:** pośrednie przekształcenie $XYZ\rightarrow RGB$, mnożenie przez ekspozycję i dzielenie $\mathrm{avg}/(1+\mathrm{avg})$ w `include/pathtracer.h:108-114`. Następnie wykonane jest kodowanie sRGB:

$$
C_\mathrm{sRGB}=
\begin{cases}
12.92C,&C\le0.0031308,\\
1.055C^{1/2.4}-0.055,&C>0.0031308,
\end{cases}
$$

**Implementacja:** wartości są najpierw ograniczane do [0,1], `linearToSrgb` w `include/spectral.h:231-239`; potem mnożone przez 255 i zapisane do RGBA w `include/pathtracer.h:115-128`.

## 4. Geometria sceny i przecięcia

### 4.1 Kamera i generowanie promieni

Pionowe i poziome pola widzenia są zbudowane z kierunku kamery, prawego i górnego wektora. `Camera` utrzymuje `yaw`, `pitch`, pozycję i aspect:

**Implementacja:** `Camera::look/moveLocal/generateRay`, `include/camera.h:7-41`. Ograniczenie pochylenia $\mathrm{pitch}\in[-1.55,1.55]$ rad zapobiega przeskoczeniu nad biegunami: `include/camera.h:9-12`.

Normalizacja próbki ekranu:

$$
s_x=(2u-1)\alpha,\qquad s_y=1-2v,
$$

gdzie $\alpha=W/H=320/240=4/3$ w demonstracji. **Implementacja:** `include/camera.h:35-41`, aspekt i rozmiar obrazu `src/main.cpp:118-119, 211`.

### 4.2 Trójkąty i Embree

`Scene::addTriangleMesh` kopiuje bufor wierzchołków i indeksów do geometrii Embree. `RTC_GEOMETRY_TYPE_TRIANGLE`, typy `RTC_FORMAT_FLOAT3` i `RTC_FORMAT_UINT3` są używane bezpośrednio: `src/scene.cpp:76-107`. Każdy trójkąt dostaje materiał przez `geomID`.

Dla trójkąta $A,B,C$ normalna i powierzchnia:

$$
\mathbf n=\frac{(B-A)\times(C-A)}{\|(B-A)\times(C-A)\|},\qquad
A_\triangle=\frac12\|(B-A)\times(C-A)\|.
$$

**Implementacja:** `src/scene.cpp:111-133` oblicza `crossProduct`, `twiceArea`, normalizuje i zapisuje środek, normalną i powierzchnię.

### 4.3 `Scene::intersect`

`Scene::intersect` wypełnia `RTCRayHit`, wywołuje `rtcIntersect1`, a wynikowy punkt i normalną liczy jako

$$
\mathbf p=\mathbf o+t\mathbf d,\qquad
\mathbf n=\operatorname{normalize}(\mathbf N_g),
\qquad
\mathbf n\leftarrow-\mathbf n\ \text{gdy}\ \mathbf n\cdot\mathbf d>0.
$$

**Implementacja:** `src/scene.cpp:537-578`. Odwrócenie normalnej czyni ją przeciwną kierunkowi promienia, więc scena jest traktowana jako dwustronny hitter; nie ma osobnego reprezentowania powierzchni wewnątrz.

### 4.4 ONB i sampling półkuli

Funkcja `sampleCosineHemisphere` buduje pomocniczy kierunek, tangentę i bitangentę:

$$
\mathbf t=\operatorname{normalize}(\mathbf n\times\mathbf h),\qquad
\mathbf b=\mathbf n\times\mathbf t,
$$

gdzie $\mathbf h=(0,1,0)$ lub $(1,0,0)$, by uniknąć równoległości z $\mathbf n$. **Implementacja:** `include/math_types.h:133-157`. Względne $r_1,r_2$ dają:

$$
\phi=2\pi r_1,\quad r=\sqrt{r_2},\quad
z=\sqrt{1-r_2},\quad
\mathbf d=t(r\cos\phi)+b(r\sin\phi)+nz.
$$

**Implementacja:** `include/math_types.h:137-157`. Alternatywna implementacja identycznej konstrukcji istnieje w `include/pathtracer.h:435-464`.

## 5. BRDF, transport i integracja ścieżki

### 5.1 Jednofalowe równanie renderowania Kajiya

Dla ustalonego $\lambda$ model ma postać

$$
L_o(\mathbf p,\omega_o,\lambda)
=L_e(\lambda)+
\int_{\Omega^+}
f_r(\mathbf p,\omega_i,\omega_o,\lambda)
L_i(\mathbf p,\omega_i,\lambda)
(\mathbf n\cdot\omega_i)\,d\omega_i.
$$

**Implementacja:** rekurencyjne sumowanie emisyjne, direct lighting i incoming w `include/pathtracer.h:479-679`. Poprawna, dyskretna logika końcowa zwraca

$$
T_\mathrm{seg}(L_e+L_\mathrm{direct}+A\,L_\mathrm{incoming}),
\qquad
T_\mathrm{seg}=e^{-\sigma_a t}.
$$

**Implementacja:** `include/pathtracer.h:479-679`, szczególnie `segmentTransmittance` w `include/pathtracer.h:513-516` i wynik w `include/pathtracer.h:677-679`.

Model jest jednofalowy: bieżący $\lambda$ jest przesyłany przez całą ścieżkę i nie tworzy się macierz redystrybucji, przestrzeń koloru i polaryzacji. Jest to aproksymacja obliczeniowa pełnej radiometrii.

### 5.2 Lambert i cosine sampling

Lambertowska BRDF jest

$$
f_r(\lambda)=\frac{A(\lambda)}{\pi},
$$

a PDF próbkowania kosinusowego:

$$
p(\omega_i)=\frac{\mathbf n\cdot\omega_i}{\pi}.
$$

**Implementacja:** albedo jest pobierane jako `mat.albedo.evaluate(wavelengthNm)` w `include/pathtracer.h:577-577`; PDF i kierunek są liczone w `include/pathtracer.h:662-668`. Iloczyn /$/$ zachowuje estimator:

$$
\frac{f_r(\lambda)\cos\theta}{p(\omega)}
=A(\lambda).
$$

**Implementacja:** dzięki temu $\beta_\mathrm{nowy}=T_\mathrm{seg}A(\lambda)\beta_\mathrm{stary}$ jest reprezentowane przez mnożenie `throughput` przez albedo i transmittancję: `include/pathtracer.h:668-678`.

Szachownica zmienia albedo o stały czynnik 0.65 dla jednej parzystości kafli o rozmiarze 2 m:

$$
A\leftarrow
\begin{cases}
0.65A,&( \lfloor x/2\rfloor+\lfloor z/2\rfloor)\bmod2\ne0,\\
A,&\text{w przeciwnym razie}.
\end{cases}
$$

**Implementacja:** `include/pathtracer.h:578-583`, kafelki są planowane przez geometrię podłogi w `src/main.cpp:173-186`.

### 5.3 Direct light sampling i power heuristic

Powierzchnia próbuje losowo wybrać światło terenowe i punkt trójkąta. Wagi BALANCE:

$$
w_{\mathrm{BSDF}}=\frac{p_{\mathrm{BSDF}}^2}{p_{\mathrm{BSDF}}^2+p_{\mathrm{light}}^2},
$$

co redukuje wpływ dwóch różnych PDF. **Implementacja:** `powerHeuristic` w `include/pathtracer.h:219-232`; funkcja zwraca 1 gdy drugi PDF wynosi 0 i 0 gdy pierwszy wynosi 0.

`AreaLightSample` przeprowadza wybór trójkąta proporcjonalnie do skumulowanej powierzchni i wybór barycentryczny:

$$
\mathbf p=(1-\sqrt u)A+\sqrt u(1-v)B+\sqrt u v C,
\qquad p_A=1/A_{\mathrm{total}},\ p_\Omega=p_A\frac{d^2}{\cos\theta_L}.
$$

**Implementacja:** wybór i barycentry w `src/scene.cpp:599-631`; metryka solid-angle w `src/scene.cpp:633-645`.

Dla powierzchni:

$$
L_\mathrm{direct}
=A(\lambda)L_e(\lambda)
\frac{\cos\theta_s\cos\theta_l}
{\pi d^2 p_A}
w_{\mathrm{MIS}}\,T_\mathrm{ext},
\qquad
T_\mathrm{ext}=e^{-(\sigma_a+\sigma_s)d}.
$$

**Implementacja:** `include/pathtracer.h:602-640`. Dodatkowo kolor fosforowy i statyczna emisja są osobno rejestrowane do transient filmu.

### 5.4 Ośrodki jednorodne i nośniki

Jeżeli $\sigma_s>0$, dystans rozproszenia losowany jest wykładniczo:

$$
t_s=-\frac{\ln(1-u)}{\sigma_s},\qquad u\sim U(0,1),
$$

gdy $t_s<t_\mathrm{far}$ lub najbliższe przecięcie. **Implementacja:** `include/pathtracer.h:345-353, 398-425`. Transmittancja absorpcyjna segmentu:

$$
T=e^{-\sigma_a t}.
$$

**Implementacja:** `traceMediumScatter` i `tracePath` w `include/pathtracer.h:346-347, 507-516, 622-624`.

Rozproszenie izotropowe w medium używa jednostajnego kierunku na sferze:

$$
z=1-2u,\quad \phi=2\pi v,\quad
\mathbf d=(\sqrt{1-z^2}\cos\phi,\sqrt{1-z^2}\sin\phi,z).
$$

**Implementacja:** `include/pathtracer.h:398-412`; PDF fazowe wynosi $1/(4\pi)$ w `include/pathtracer.h:385-395`.

Stałe medium demonstracyjne nie są ustawiane: domyślnie $\sigma_a=\sigma_s=0$, indeks grupowy 1.0. **Implementacja:** `include/scene.h:69-81, 169-172`; `HomogeneousMedium::isValid` wymusza dodatni indeks i nieujemne współczynniki.

## 6. Głębokość, emisja i składanie ścieżki

### 6.1 Maksymalna głębokość i zakończenie

Pętla nie ma Russian Roulette ani minimalnego progu throughput. Jedyny warunek iteracyjny to

$$
\mathrm{depth}\ge \mathrm{maxDepth}\Rightarrow0.
$$

**Implementacja:** `tracePath` w `include/pathtracer.h:479-481`. W workerze `maxDepth=3`, a głębokość zaczyna się od 0 i jest zwiększana przez wszystkie rekursje: `src/render_worker.cpp:113-115`, `include/pathtracer.h:91-99, 668-678, 419-425`. Odpowiada to maksymalnie 3 poziomom w strukturze ścieżki, ściśle od 0 do 2 przy brzegu stopu.

### 6.2 Niebo i powierzchnie

Brak trafienia zwraca:

$$
L_\mathrm{sky}=I_\mathrm{env}S(\lambda)
(0.85(1-s)+0.35s),
\qquad s=0.5(d_y+1),
$$

z absorpcją $e^{-\sigma_a t_{\mathrm{f ar}}}$. **Implementacja:** $d_y$ i współczynniki gradientu w `include/pathtracer.h:499-506`. `Scene::getEnvironmentRadiancePerNm` realizuje $I_{\mathrm{env}}S(\lambda)$: `src/scene.cpp:162-172`.

Po trafieniu emisja jest rozdzielana od klasycznej BRDF. Jeśli punkt ma emisyjny materiał bez fosforu, jego wkład jest natychmiast zwracany z MIS i transmittancją: `include/pathtracer.h:520-544`. Dla fosforu emisja i odbicie albedo są sumowane w tym samym trafieniu: `include/pathtracer.h:520-577, 677-679`.

## 7. Architektura wykonania i progresywna integracja

Każda pasaż renderuje TBB wierszami pikseli. Piksel jest próbkowany losowo po współrzędnej:

$$
u=\frac{x+\xi_1}{W},\qquad v=\frac{y+\xi_2}{H}.
$$

**Implementacja:** `tbb::parallel_for` i `generateRay(u,v)` w `include/pathtracer.h:62-99`.

Bufer klatki jest kumulacyjny:

$$
B_N=B_{N-1}+XYZ,\qquad
\bar B_N=B_N/N.
$$

**Implementacja:** `accumulationBuffer` i `sampleCount` w `include/pathtracer.h:27-40, 60-107, 129-160`. Reset zeruje bufor przy zmianie kamery lub ustawień: `include/pathtracer.h:129-160` i zmiana generation w `src/render_worker.cpp:64-92`.

Worker działa w osobnym wątku, co 1/30 s, publikuje progresywnie 3 pasaże i kopiuje bufor RGBA pod mutexem:

$$
\Delta t_\mathrm{render}=1/30\ \mathrm{s}.
$$

**Implementacja:** `renderInterval=1/30` w `include/render_worker.h:27-27`; aktualizacja i publikacja w `src/render_worker.cpp:63-127`. Początkowa część czasu integruje fosfor co 1/30 s:

**Implementacja:** `phosphorUpdateIntervalSeconds=1/30` w `src/render_worker.cpp:100-112`.

Główna pętla wykonuje zdarzenia GLFW, ruch kamery i kopiowanie opublikowanego obrazu do tekstury OpenGL. Każde 3 pasaże tworzą nową wersję: `src/main.cpp:242-299`; GPU jest tu tylko prezentacją, nie wykonuje ścieżek.

## 8. Podsumowanie uproszczeń i ścisłości

- **Ścisła część implementacji:** geometria tła/intersection Embree, Monte Carlo, COS sampling, Lambertiana, law absorption $\exp(-\sigma t)$ i trapezowe/analytical integration inside source.
- **Przybliżenia:** CIE 1931 jest opisane gaussowsko, a nie oficjalną tabelą próbek; konwersja RGB jest macierzą 3×3; niebo jest gradientem, a nie środowiskową HDR; materiał jest wyłącznie dyfuzyjny.
- **Brak pełnej fizyki:** brak macierzy redystrybucji widma, fluorescencja/Stokes nie zmienia $\lambda$ ścieżki, brak Russian Roulette, brak zależnego od fali rozpraszania objętościowego poza współczynnikiem medium, brak polaryzacji i brak innych BRDF poza Lambert.
- **Dyskretyzacja:** próbkowanie/CDF/CIE co 1 nm, całki energetyczne co 1 nm, 320×240 pikseli w demonstracji, 3 pasaże renderujące i maksymalna głębokość 3.
