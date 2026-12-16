# Materiał fosforescencyjny — teoria i implementacja

## 1. Fundamenty: od stałej i fotonu do stanu wzbudzonego

### 1.1 Fizyczna sekwencja luminescencji

Materiał absorbuje foton o fotonic energy

$$
E_\gamma=\frac{hc}{\lambda},
\qquad h=6.62607015\times10^{-34}\ \mathrm{J\,s},
\quad c=299792458\ \mathrm{m\,s^{-1}}.
$$

**Implementacja:** stałe `planckConstant` i `speedOfLightMetersPerSecond` w `src/scene.cpp:10-12`; energia dla każdego długości jest liczone jako `h*c/(lambda*1e-9)` w `Scene::getEmissionRadiancePerNm` i jako $h c/\lambda$ w całkowaniu w `src/scene.cpp:29-40, 238-255`.

Modele reprezentują uprawę abstrakcyjnie:

1. Absorpcja wprowadza populację tripletową.
2. Przejścia są opóźnione w czasie.
3. Emisja jest opisana osobnym widmem fotonowym i wykładniczą stałą zaniku.

Kod nie implementuje stanów singlet/tryplet jako osobnych stanów kwantowych. `PhosphorProperties` zawiera jedynie populację ułamkową, wydajność, czas życia i parametry wydajności. **Implementacja:** `include/scene.h:21-35`; populacje per-trójkąt w `include/scene.h:160-167`.

### 1.2 Stałe i parametry materiału fosforu

`PhosphorProperties` ma pięć parametrów:

| Parametr | Typ / znaczenie | Domyślny układ |
|---|---|---|
| `absorption` | bezwymiarowe spectrum absorpcji | brak domyślnego listowego; zero lub konstrukcja |
| `emissionPhotonSpectrum` | funkcja prawdopodobieństwa fotonów | stała 1.0 |
| `quantumYield` | fotony emitowane / zdarzenia | 0.8 |
| `lifetimeSeconds` | czas życia 1/e populacji | 25 s |
| `siteDensityPerSquareMeter` | gęstość miejsc | $10^{15}\ \mathrm{m^{-2}}$ |
| `excitationEnergyJoules` | minimalna energia magazynowania/miejsce | $3\times10^{-19}\ \mathrm{J}$ |

**Implementacja:** domyślne wartości i pola w `include/scene.h:21-35`. Zasady walidacji:

- absorpcja nie przekracza 1,
- wydajność jest w [0,1],
- lifetime > 0,
- gęstość miejsc i energia są dodatnie,
- średnia energia emitowanych fotonów nie przekracza excitationEnergy,
- absorpcja + albedo nie przekracza 1 dla każdego 1 nm.

**Implementacja:** `validatePhosphor` w `src/scene.cpp:43-72`.

### 1.3 Demonstracyjny materiał `SrAl2O4:Eu,Dy`

W scenie:

- albedo sfery jest listą 360–830 nm z wartościami 0.80–0.85,
- absorpcja ma pasmo 400–435 nm, maksymalnie 0.20 przy 415 nm,
- emisja jest trójkątnym pasmem 485–565 nm z maksimum 520 nm,
- quantum yield = 0.8,
- lifetime = 25 s,
- site density = $1.2\times10^{22}\ \mathrm{m^{-2}}$,
- excitation energy = $3.2\times10^{-19}\ \mathrm J$.

**Implementacja:** `src/main.cpp:126-162`. Komentarz opisuje materiał jako styl `SrAl2O4:Eu,Dy`; `include/scene.h:21-35` nie zawiera nazwy chemicznej ani poprawnej tablicy krzywych.

Niebiesko-turkusowy wariant BGW9 istnieje jako zakomentowana emisja 455–530 nm, peak 488 nm: `src/main.cpp:156-159`.

### 1.4 Przesunięcie Stokesa i aproksymacja

Absorpcja jest koncentrowana na 400–435 nm, emisja na 485–565 nm. Dla tych pasm średnia fotonowa energia emisji jest zwykle niższa od energii światła wzbudzającego.

W kodzie energia wzbudzenia jest sprawdzana jako:

$$
\bar E_\mathrm{exc}\ge E_\mathrm{excite}=3.2\times10^{-19}\ \mathrm J
\quad\Rightarrow\quad
 \bar E_\mathrm{exc}+10^{-30}<E_\mathrm{excite}\Rightarrow \mathrm{błąd}.
$$

**Implementacja:** `src/scene.cpp:445-455, 502-503`. To nie jest pełna zasad Stokesa: kod dopuszcza tylko wydajność i waliduje poprawność energii, bez śledzenia multipletów i vibrational relaxation.

## 2. Reprezentacja widmowa i interpolacja

Widmo absorpcji i emisji używa tego samego `SpectralDistribution`. $A(\lambda)$ jest albedo/absorpcyjnym ułamkiem; `emissionPhotonSpectrum` jest rozkładem prawdopodobieństwa fotonów. **Implementacja:** `include/scene.h:21-29`.

Stałe widma są 360–830 nm i dyskretyzowane co 1 nm:

**Implementacja:** `include/spectral.h:11-12, 96-104, 130-166`. W obu spectrumach używana jest linowa interpolacja:

$$
S(\lambda)=(1-a)S_0+aS_1,\qquad
a=\frac{\lambda-\lambda_0}{\lambda_1-\lambda_0}.
$$

**Implementacja:** `SpectralDistribution::evaluate` w `include/spectral.h:42-60`.

### 2.1 Normalizacja emisji

Dla emisji fotonowej $\Phi(\lambda)$:

$$
Z_\Phi=\int_{360}^{830}\Phi(\lambda)d\lambda,
\qquad
p_\Phi(\lambda)=\frac{\Phi(\lambda)}{Z_\Phi}.
$$

**Implementacja:** normalizacja zintegrowana 1-nm trapezami w `Scene::addTriangleMesh`, `src/scene.cpp:104-109`; całkowanie ogólne w `src/scene.cpp:14-26`.

Normalizacja jest zapisywana jako

$$
N_\Phi=Z_\Phi^{-1}.
$$

**Implementacja:** `emissionSpectrumNormalizations[geomID]` w `src/scene.cpp:104-109` i macierz geometryczna w `include/scene.h:164-165`.

### 2.2 CDF i losowanie emitowanego fotonu

Jeżeli chcemy spróbkować widmo emisji:

$$
u\sim U(0,Z_\Phi),\qquad
\mathrm{CDF}_\Phi(\lambda)=\int_{360}^{\lambda}\Phi(\lambda')d\lambda',
\qquad
\lambda_\mathrm{emit}=\min\{\lambda:\mathrm{CDF}_\Phi(\lambda)\ge u\}.
$$

**Implementacja:** `sampleSpectralWavelength` w `include/spectral.h:130-166`.

Zwrócona PDF jest

$$
p_\Phi(\lambda_\mathrm{emit})=\frac{\Phi(\lambda_\mathrm{emit})}{Z_\Phi}.
$$

**Implementacja:** `include/spectral.h:158-166`. Konwersja widma na $XYZ$ dzieli przez tę PDF:

**Implementacja:** wzór $\widehat{XYZ}=L_\lambda/p_\lambda\cdot(\bar x,\bar y,\bar z)/Y_{\mathrm{int}}$ w `include/spectral.h:211-221`.

## 3. Dynamika populacji: ładowanie i zaniku

### 3.1 Populacja per trójkąt

Stan jest skalarem jednej populacji na trójkąt:

$$
n_i(t)\in[0,1],
$$

gdzie $n=1$ oznacza 1 wzbudzoną osobę na jedno miejsce, a populacja zero oznacza brak stanu wzbudzonego. **Implementacja:** `phosphorPopulations[geomID][primID]` w `include/scene.h:160-167`, inicjalizacja zerem w `src/scene.cpp:94-109`.

Każda pętla czasowa aktualizuje per-triangle excitation rate:

**Implementacja:** `excitationRates`, `phosphorExcitationRates` i update w `src/scene.cpp:281-532`.

### 3.2 Absorpcja mocy i fotonów

Dla jednej długości fali prąd promieniowania padającego:

$$
I_\mathrm{inc}(\lambda)=
\pi L_\mathrm{env}(\lambda)+
\sum_\ell G_\ell L_{\ell}(\lambda),
$$

gdzie geometry factor $G_\ell$ sumuje powierzchnię źródła, cosinusy i transmittancję:

$$
G_\ell=
\frac12A_\ell
\frac{\cos\theta_\ell\cos\theta_s e^{-\sigma_\mathrm{ext}d}}
{d^2}.
$$

**Implementacja:** widmo źródła i liczenie $G_\ell$ w `src/scene.cpp:356-440`; `pi*environmentRadiance` i suma źródeł w `src/scene.cpp:442-455`.

Moc absorbowana na m²:

$$
P_\mathrm{abs}=
\sum_\lambda I_\mathrm{inc}(\lambda) A_\mathrm{abs}(\lambda)\Delta\lambda.
$$

**Implementacja:** `absorbedRadiance`, `absorbedPowerPerArea` w `src/scene.cpp:442-466`.

Photon rate na m² i excitation rate per site:

$$
\dot N_\gamma=
\sum_\lambda
I_\mathrm{inc}(\lambda)A_\mathrm{abs}(\lambda)
\frac{\lambda}{hc}\Delta\lambda,
\qquad
R_\mathrm{exc}=\frac{\dot N_\gamma}{\rho_\mathrm{sites}}.
$$

**Implementacja:** `absorbedPhotonRatePerArea` i `excitationRate` w `src/scene.cpp:450-470`.

Domyślnie $\rho_\mathrm{sites}=1.2\times10^{22}\,\mathrm{m^{-2}}$ i kod sprawdza, że $\bar E_\mathrm{exc}<E_\mathrm{stored}$ powoduje błąd. **Implementacja:** `src/main.cpp:162`, `src/scene.cpp:470-479`.

### 3.3 Kinetyka ładowania i zaniku

Równanie stanu:

$$
\frac{dn}{dt}=R_\mathrm{exc}(1-n)-\frac{n}{\tau},
$$

gdzie $(1-n)$ jest prostą aproksymacją niezależnych miejsc i nie zawiera osobnego rozkładu pułapek. **Implementacja:** równanie nie jest rozwiązane numerycznie krok po kroku w kodzie; faktyczna aktualizacja dokładnie integruje ją w postaci zamkniętej w `src/scene.cpp:494-513`.

Po przedefiniowaniu

$$
R_\mathrm{tot}=R_\mathrm{exc}+\frac1\tau,
\qquad
n_\mathrm{eq}=\frac{R_\mathrm{exc}}{R_\mathrm{tot}},
$$

solver ciągły:

$$
n(t+\Delta t)=n_\mathrm{eq}+(n(t)-n_\mathrm{eq})e^{-R_\mathrm{tot}\Delta t}.
$$

**Implementacja:** `inverseLifetime`, `totalRate`, `equilibriumPopulation`, `decay`, `newPopulation` w `src/scene.cpp:494-500`.

Gdy sky off, $R_\mathrm{exc}=0$ i równanie redukuje się do:

$$
n(t+\Delta t)=n(t)e^{-\Delta t/\tau},
\qquad
\tau=25\ \mathrm{s}.
$$

**Implementacja:** ta sama closed-form w `src/scene.cpp:494-500`, ustawienie sky intensity 0 w `src/main.cpp:55-63`; lifetime 25 s w `src/main.cpp:161`.

### 3.4 Ilość zanikłych stanów i bilans energii

Ilość emisji decay w kroku:

$$
N_\mathrm{decay}
=
n_\mathrm{eq}\Delta t+
(n_0-n_\mathrm{eq})
\frac{1-e^{-R_\mathrm{tot}\Delta t}}{R_\mathrm{tot}}
\ \cdot\frac1\tau.
$$

**Implementacja:** `decayedPopulation` w `src/scene.cpp:500-504`.

Przy wzbudzeniu pochłoniętym zdarzeń na miejsce:

$$
\max(n_\mathrm{new}-n_\mathrm{old}+N_\mathrm{decay},0).
$$

**Implementacja:** `absorbedEventsPerSite` w `src/scene.cpp:505-513`.

Bilans energia jest:

$$
E_\mathrm{abs}
=\rho_\mathrm{sites}N_\mathrm{abs}\bar E_\mathrm{exc},
$$

$$
E_\mathrm{em}
=\rho_\mathrm{sites}N_\mathrm{decay}Y
\bar E_\gamma,
$$

$$
\Delta E_\mathrm{stored}
=\rho_\mathrm{sites}(n_\mathrm{new}-n_\mathrm{old})E_\mathrm{stored}.
$$

**Implementacja:** `PhosphorEnergyBalance` i wszystkie trzy składowe w `include/scene.h:42-44` oraz w aktualizacji w `src/scene.cpp:512-520`; $E_\mathrm{em}$ używa średniej energii `meanEmissionPhotonEnergies[geomID]` w `src/scene.cpp:516-527`.

Kod sprawdza

$$
E_\mathrm{abs}-E_\mathrm{em}-\Delta E_\mathrm{stored}\ge-10^{-12}.
$$

**Implementacja:** `heatLoss` i threshold `1e-12` w `src/scene.cpp:528-530`.

## 4. Spektralne emisje i moc

### 4.1 Radiancja fosforu

Moc emitowana na jednostkę powierzchni dla długości fali $\lambda$ wynosi

$$
L_\mathrm{phosphor}(\lambda)
=
\frac{\rho_\mathrm{sites}n}{\tau}
Y
\frac{hc}{\lambda}
\Phi(\lambda)
N_\Phi
\frac1\pi.
$$

**Implementacja:** `Scene::getEmissionRadiancePerNm` w `src/scene.cpp:238-255`. `n/tau` daje szybkość zaniku populacji, $Y$ jest wydajnością fotonową, $hc/\lambda$ energią fotonu, $\Phi N_\Phi$ znormalizowanym widmem fotonowym, a dzielenie przez $\pi$ zamienia strumień na radiancję Lamberta.

To jest radiancja jednego zakresu $\lambda$; w przeciwieństwie do pełnej macierzy redystrybucji Stokesa nie zachowuje korelacji między różnymi długościami fali.

### 4.2 Całka emisji dla filmu przejściowego

Dla ostatniego kroku symulacji $[t_0,t_1]$ zintegrowana energia emisji na nm wynosi

$$
E_\Phi(\lambda)
=
\frac{\rho_\mathrm{sites}}{\pi}
N_\mathrm{decay}(t_0,t_1)
Y
\frac{hc}{\lambda}
\Phi(\lambda)N_\Phi.
$$

**Implementacja:** `getPhosphorEmissionEnergyPerNm` w `src/scene.cpp:257-281`. `N_\mathrm{decay}` jest liczone z populacji początkowej i równowagowej osobno dla każdego przedziału:

$$
n_\mathrm{eq}\Delta t+
(n_\mathrm{initial}-n_\mathrm{eq})
\frac{e^{-Rt_a}-e^{-Rt_b}}{R}.
$$

**Implementacja:** `src/scene.cpp:257-281`.

### 4.3 Populacja i dostępność emisji

`hasEmission` zwraca prawdę, gdy włączona jest statyczna emisja albo gdy:

$$
n>0,\qquad Y>0.
$$

**Implementacja:** `Scene::hasEmission` w `src/scene.cpp:283-290`.

Materiał statyczny ma `lightEnabled[geomID]` oraz niezerową `emission`. **Implementacja:** `Scene::getStaticEmissionPerNm` i `setLightEnabled` w `src/scene.cpp:224-238, 164-172`.

## 5. Integracja z transportem światła

### 5.1 Rozdzielenie dwóch procesów po trafieniu

Przy trafieniu w `(geomID,primID)` rozdziela się:

1. klasyczne odbicie Lambertia,
2. niezależna emisja własna fosforu.

Klasyczny człon zachowuje bieżące $\lambda$ i mnoży `throughput`:

$$
\beta_\mathrm{new}
=T_\mathrm{seg}A(\lambda)\beta_\mathrm{old}.
$$

**Implementacja:** `tracePath` w `include/pathtracer.h:577-678`; albedo jest pobierane w linii 577, transmittancja segmentu w liniach 513-516, a rekurencyjny `throughput` w liniach 668-678.

Wzorem dla fosfor:

$$
L_\mathrm{sum}=L_\mathrm{phosphor}+L_\mathrm{direct}+A L_\mathrm{incoming}.
$$

**Implementacja:** `include/pathtracer.h:520-577, 677-679`.

### 5.2 Nieprzerwany wzór

Emisja fosforu nie losuje nowego $\lambda$ po trafieniu. Ścieżka zachowuje tę samą próbkę `WavelengthSample`:

**Implementacja:** `wavelength` jest przekazywane przez referencję i nie jest zastępowane w gałęzi powierzchni: `include/pathtracer.h:468-477, 520-577, 668-678`.

Konwersja emisji do XYZ jest osobnym etapem:

$$
\widehat{XYZ}
=
\frac{L_\mathrm{ph}(n,\lambda)}{p_\lambda}
\frac{(\bar x,\bar y,\bar z)}{Y_\mathrm{int}}.
$$

**Implementacja:** `spectralRadianceToXYZ` w `include/spectral.h:211-221`; rekursja przekazuje jej wartość `radiancePerNm` z `tracePath`.

### 5.3 Oświetlenie bezpośrednie i ładowanie energii

Estymator bezpośredni BRDF oświetla powierzchnię jednocześnie z obliczeniem klasycznego albedo:

$$
L_\mathrm{direct}=A(\lambda)L_e(\lambda)
\frac{\cos\theta_s\cos\theta_l w_\mathrm{MIS}T_\mathrm{ext}}
{\pi d^2p_A}.
$$

**Implementacja:** `include/pathtracer.h:602-640`. `Scene::advanceTime` oddzielnie oblicza ekspozycję powierzchni z nieba i statycznych światł powierzchniowych, a nie z bieżących próbek Monte Carlo.

Environment:

$$
P_\mathrm{abs,env}
=\sum_\lambda
(\pi L_\mathrm{env})A_\mathrm{abs}(\lambda)\Delta\lambda.
$$

**Implementacja:** `src/scene.cpp:442-455`.

Po wyłączeniu światła `lightEnabled=false` usuwa wzbudzenie statycznymi źródłami, a natężenie otoczenia 0 usuwa wzbudzenie niebem. **Implementacja:** `Scene::setLightEnabled` w `src/scene.cpp:164-172` i `onKey` w `src/main.cpp:49-68`.

### 5.4 Waga Lamberta i brak redystrybucji widma

Gałąź `throughput *= segmentTransmittance * albedo` mnoży tylko albedo i nie skaluje członu odbicia widmem absorpcji. $A_\mathrm{abs}$ służy osobno ładowaniu kinetycznemu. Taki podział nie podwaja absorpcji i odbicia w BRDF, ale oznacza brak stochastycznej zamiany długości fali i brak konwersji Stokesa w `tracePath`.

**Implementacja:** `include/pathtracer.h:577-679`; walidacja $A+A_\mathrm{abs}\le1$ w `src/scene.cpp:66-72`.

## 6. Kalibracja percepcyjna dzień/noc

### 6.1 Stałe demonstracyjne

`main.cpp` ustawienia:

| Stan | Parametr | Wartość | Znaczenie |
|---|---|:---:|---|
| Sky ON | `demoSkyIntensity` | 4.5 | daylight environment |
| Sky ON | `skyOnExposureEV` | -0.5 | default Reinhard exposure |
| Sky OFF | `skyOffExposureEV` | 3.8 | dark-adaptation gain |

**Implementacja:** `src/main.cpp:12-16, 26, 49-68`.

Widmo nieba jest listą dyskretnych punktów:

$$
\{360:0.65,420:0.85,480:1.0,550:1.0,
600:0.98,650:0.92,700:0.85,830:0.65\}.
$$

**Implementacja:** `src/main.cpp:125-131`.

Albedo podłoża wynosi 0.72, szachownica ma kafle co 2 m, a drugi stan mnoży albedo przez 0.65. **Implementacja:** `src/main.cpp:172-186`, `include/pathtracer.h:578-583`.

### 6.2 EV transition

Ekspozycja jest ustawiana przez

$$
s_\mathrm{EV}=2^{EV}.
$$

Wynika stąd:

$$
s_\mathrm{ON}=2^{-0.5}\approx0.7071,
\qquad
s_\mathrm{OFF}=2^{3.8}\approx13.9288.
$$

**Implementacja:** `include/pathtracer.h:165-170`, `src/main.cpp:14-16, 49-68`.

Stan ON używa małego EV mimo intensywnego nieba o wartości 4.5, więc odbicie od podłoża i sfery dominuje nad emisją. Stan OFF zeruje niebo i ustawia $EV=3.8$, więc cyfrowy wzmocniony zysk jest około $13.9288/0.7071\approx19.70$ razy większy.

### 6.3 L: toggle and simulation

Klawisz L przełącza niebo, ekspozycję i tytuł okna. `setEnvironmentIntensity(0 lub 4.5)` i `setExposureEV` są synchronizowane przez mutex, a worker resetuje akumulację przez zmianę generacji. **Implementacja:** `src/main.cpp:49-68`, `src/render_worker.cpp:44-51, 63-92`.

Worker advances the population approximately 30 times/s:

**Implementacja:** `src/render_worker.cpp:100-112, 113-127`.

To rozdzielenie jest fizyczne i percepcyjne:

- niebo i światła definiują fizyczną ekspozycję źródła,
- EV jest percepcyjną adaptacją cyfrową,
- fosfor $\tau=25$ s definiuje czas utrzymywania emisji.

## 7. Architektura kompletna bottom-up

### 7.1 Inicjalizacja

`main` tworzy `Scene`, widmo nieba, sferę i podłoże, a następnie kamerę i `RenderWorker`. **Implementacja:** `src/main.cpp:118-230`.

### 7.2 Dynamika

Worker co 1/30 s wywołuje `Scene::advanceTime(delta)` i ponownie oblicza populacje. **Implementacja:** `src/render_worker.cpp:100-112`.

### 7.3 Rendering

Przy każdym trafieniu w powierzchnię wykonuje się:

1. static emission or phosphor emission,
2. direct area-light term,
3. cosine-sampled reflected continuation,
4. throughput and segment attenuation.

**Implementacja:** `include/pathtracer.h:479-679`.

Worker wykonuje 3 pasaże z maksymalną głębokością 3 na tick renderowania i publikuje RGBA 4 kanałów. **Implementacja:** `src/render_worker.cpp:113-127`.

### 7.4 Ograniczenia fizyczne

- brak osobnych stanów kwantowych singlet/tryplet,
- brak rozkładu głębokości pułapek i zaniku wielowskaźnikowego,
- jedna populacja i jedna $\tau$,
- brak konwersji długości fali przy absorpcji i brak macierzy redystrybucji Stokesa,
- brak jawnych przejściowych prawdopodobieństw kwantowych zależnych od czasu,
- brak samonagrzewania i wygaszania,
- emisja i populacja są zredukowane do izotropowej radiancji Lamberta,
- absorpcja jest napędzana niebem i powierzchniowymi źródłami, natomiast po wyłączeniu nieba nie ma wzbudzenia.

These are deliberately demonstracyjne, while closed-form population and energy balance remain internally consistent.
