import type { Metadata } from "next";
import { headers } from "next/headers";
import Image from "next/image";
import { Suspense } from "react";

import { Arrow } from "@/components/ui/arrow";
import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
import { TiltCard } from "@/components/motion/tilt-card";
import { PageLinks } from "@/components/pages/page-links";
import { CodeTabs } from "@/components/site/code-tabs";
import { ConnectionLanes } from "@/components/site/connection-lanes";
import { Faq } from "@/components/site/faq";
import { GameMarquee } from "@/components/site/game-marquee";
import { JamCards } from "@/components/site/jam-cards";
import { KumiPreview } from "@/components/site/kumi-preview";
import { KumiTour } from "@/components/site/kumi-tour";
import { Gauge } from "@/components/site/gauge";
import { SaveSlots } from "@/components/site/save-slots";
import { NetworkStatus } from "@/components/site/network-status";
import { Physics2d } from "@/components/site/physics-2d";
import { Physics3d } from "@/components/site/physics-3d";
import { RewindShot } from "@/components/site/rewind-shot";
import { ServerBrowser } from "@/components/site/server-browser";
import { StartLink } from "@/components/site/start-link";
import { EngineStrip } from "@/components/site/engine-strip";
import { HeroScene } from "@/components/site/hero-scene";
import { StatStrip } from "@/components/site/stat-strip";
import { PricingPlans } from "@/components/site/pricing-plans";
import { Stories } from "@/components/site/stories";
import { WorldLayers } from "@/components/site/world-layers";
import { ScrollWorld } from "@/components/world/scroll-world";
import { heroPick, heroScenes, heroStyle, type SavedHero } from "@/lib/hero";
import type { Language } from "@/lib/i18n";
import { landingContent, type LandingContent } from "@/lib/landing";
import { crew, panelChart, panelGames, pictureAlt } from "@/lib/site-data";
import { listed, monthlyPrice, plansOnShow, publicOffers, type PublicOffers } from "@/lib/listing";
import { cardsOf, type PlanCard } from "@/lib/plan-cards";
import { freePlan } from "@/lib/plans";
import type { ShownJams } from "@/lib/jams";
import { getSite, siteOrigin } from "@/lib/site";
import { fetchShownJams } from "@/lib/site-fetch";

import styles from "./page.module.css";

// Every word comes from the content of the site, the admin can change it and hide whole sections
function Landing({ content: c, docsUrl, language, cards, offers, hero, jams }: { content: LandingContent; docsUrl: string; language: Language; cards: PlanCard[]; offers: PublicOffers | null; hero?: SavedHero; jams: ShownJams | null }) {
  const scenes = heroScenes(hero, language);
  const pricing = c.pricing.visible && cards.length > 0; // A headline over no plans would say nothing
  // A row left empty in the admin isn't a story
  const stories = c.stories.items.filter((story) => story.quote.trim() && story.name.trim());

  return (
    <>
      {c.nav.visible && (
        <header className={styles.nav}>
          <Logo href="/" />
          <nav className={styles.links} aria-label="Sections">
            {c.games.visible && <a href="#games">{c.nav.games}</a>}
            {c.worlds.visible && <a href="#worlds">{c.nav.worlds}</a>}
            {c.features.visible && <a href="#features">{c.nav.features}</a>}
            {c.rooms.visible && <a href="#rooms">{c.nav.rooms}</a>}
            {c.panel.visible && <a href="#panel">{c.nav.panel}</a>}
            {c.engine.visible && <a href="#engine">{c.nav.engine}</a>}
            {c.developers.visible && <a href="#developers">{c.nav.developers}</a>}
            {docsUrl && <a href={docsUrl}>{c.nav.docs}</a>}
            {pricing && <a href="#pricing">{c.nav.pricing}</a>}
            {c.faq.visible && <a href="#faq">{c.nav.faq}</a>}
          </nav>
          <StartLink label={c.nav.start} open={c.nav.open} />
        </header>
      )}

      {c.hero.visible && (
        <section className={styles.hero} data-scenes suppressHydrationWarning>
          <style dangerouslySetInnerHTML={{ __html: heroStyle(scenes) }} />
          <script dangerouslySetInnerHTML={{ __html: heroPick(scenes, hero?.order === "random" ? "random" : "turn") }} />
          <HeroScene scenes={scenes} />
          <Reveal className={styles.heroCopy}>
            <h1 className={styles.headline}>{c.hero.title}</h1>
            <p className={styles.heroText}>{c.hero.text}</p>
          </Reveal>
        </section>
      )}

      <main className={styles.main}>
        {c.stats.visible && <StatStrip labels={c.stats} language={language} />}
        {c.highlights.visible && c.engines.items.length > 0 && <EngineStrip label={c.highlights.label} engines={c.engines.items} />}

        {c.quickstart.visible && (
          <section className={styles.quickstart} aria-label={c.quickstart.title}>
            <h2>{c.quickstart.title}</h2>

            <ol>
              {c.quickstart.steps.map((step, index) => (
                <li key={index}>
                  <Reveal delay={index * 80} className={styles.quickCell}>
                    <span className={styles.quickNumber}>{index + 1}</span>
                    <h3>{step.title}</h3>
                    <p>{step.text}</p>
                    {step.code && <code>{step.code}</code>}
                  </Reveal>
                </li>
              ))}
            </ol>
          </section>
        )}

        {c.jams.visible && jams && jams.jams.length > 0 && <JamCards jams={jams} words={c.jams} language={language} />}

        {c.marquee.visible && c.marquee.games.length > 0 && <GameMarquee label={c.marquee.label} games={c.marquee.games} />}

        {c.world.visible && <ScrollWorld stops={c.world.steps} />}

        {c.worlds.visible && (
          <section id="worlds" className={styles.section} aria-label={c.worlds.title}>
            <Reveal>
              <WorldLayers content={c.worlds} />
            </Reveal>
          </section>
        )}

        {c.games.visible && (
          <section id="games" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.games.title}</h2>
            </Reveal>

            <ul className={styles.crew}>
              {c.games.cards.map((card, index) => {
                // The pictures stay in the code, a card past the last picture starts again from the first
                const member = crew[index % crew.length];

                return (
                  <li key={index}>
                    <Reveal delay={index * 90}>
                      <TiltCard className={styles.member}>
                        <div className={styles.portrait} style={{ background: member.tone }}>
                          <Image className={styles.character} src={member.image} width={member.width} height={member.height} alt={pictureAlt[language][member.picture]} />
                        </div>
                        <h3>{card.title}</h3>
                        <p>{card.text}</p>
                      </TiltCard>
                    </Reveal>
                  </li>
                );
              })}
            </ul>
          </section>
        )}

        {c.features.visible && (
          <section id="features" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.features.title}</h2>
            </Reveal>

            <div className={styles.bento}>
              <Reveal className={styles.versusCell}>
                <div className={styles.versus}>
                  <div className={styles.fighters}>
                    <span className={styles.fighter}>
                      <b>KAYRA</b> 1,842
                    </span>
                    <span className={styles.vs}>VS</span>
                    <span className={styles.fighter}>
                      <b>MOONWORM</b> 1,851
                    </span>
                  </div>
                  <h3>{c.features.matchmaking.title}</h3>
                  <p>{c.features.matchmaking.text}</p>
                </div>
              </Reveal>

              <Reveal delay={80} className={styles.radarCell}>
                <div className={styles.radar}>
                  <ServerBrowser labels={c.features.regions} />
                  <h3>{c.features.regions.title}</h3>
                  <p>{c.features.regions.text}</p>
                </div>
              </Reveal>

              <Reveal delay={120} className={styles.potionCell}>
                <div className={styles.saves}>
                  <div className={styles.bars} aria-hidden="true">
                    <span className={styles.health}>
                      <i />
                    </span>
                    <span className={styles.mana}>
                      <i />
                    </span>
                  </div>
                  <h3>{c.features.saves.title}</h3>
                  <p>{c.features.saves.text}</p>
                </div>
              </Reveal>

              <Reveal delay={160} className={styles.seasonCell}>
                <div className={styles.season}>
                  <h3>{c.features.liveOps.title}</h3>
                  <p>{c.features.liveOps.text}</p>
                  <ol className={styles.track}>
                    {c.features.liveOps.tiers.map((tier, index) => (
                      <li key={index} className={index < 2 ? styles.tierDone : ""}>
                        <span>{index + 1}</span>
                        {tier}
                      </li>
                    ))}
                  </ol>
                </div>
              </Reveal>

              <Reveal delay={200} className={styles.lootCell}>
                <TiltCard className={styles.loot}>
                  <h3>{c.features.economy.title}</h3>
                  <p>{c.features.economy.text}</p>
                  <div className={styles.cards} aria-hidden="true">
                    <span />
                    <span />
                    <span />
                  </div>
                </TiltCard>
              </Reveal>
            </div>
          </section>
        )}

        {c.rooms.visible && (
          <section id="rooms" className={styles.section}>
            <Reveal className={styles.lead}>
              <h2 className={styles.title}>{c.rooms.title}</h2>
              <p>{c.rooms.text}</p>
            </Reveal>

            <div className={styles.roomsGrid}>
              <Reveal className={styles.rewindCell}>
                <div className={styles.rewind}>
                  <RewindShot saw={c.rooms.rewind.saw} now={c.rooms.rewind.now} />
                  <h3>{c.rooms.rewind.title}</h3>
                  <p>{c.rooms.rewind.text}</p>
                </div>
              </Reveal>

              <Reveal delay={80} className={styles.ticksCell}>
                <div className={styles.ticks}>
                  <div className={styles.tickBars} aria-hidden="true">
                    {Array.from({ length: 32 }, (_, index) => (
                      <i key={index} style={{ "--tick": index } as React.CSSProperties} />
                    ))}
                  </div>
                  <h3>{c.rooms.ticks.title}</h3>
                  <p>{c.rooms.ticks.text}</p>
                </div>
              </Reveal>

              <Reveal delay={140} className={styles.deltaCell}>
                <div className={styles.delta}>
                  <div className={styles.deltaBars} aria-hidden="true">
                    <span>
                      <b>{c.rooms.delta.json}</b>
                      <i style={{ "--size": 52 } as React.CSSProperties} />
                      <small>52 B</small>
                    </span>
                    <span>
                      <b>{c.rooms.delta.binary}</b>
                      <i style={{ "--size": 14 } as React.CSSProperties} />
                      <small>14 B</small>
                    </span>
                  </div>
                  <h3>{c.rooms.delta.title}</h3>
                  <p>{c.rooms.delta.text}</p>
                </div>
              </Reveal>
            </div>
          </section>
        )}

        {c.physics.visible && (
          <section id="physics" className={styles.section}>
            <Reveal className={styles.lead}>
              <h2 className={styles.title}>{c.physics.title}</h2>
              <p>{c.physics.text}</p>
            </Reveal>

            <div className={styles.physicsGrid}>
              {(
                [
                  [c.physics.three, styles.three, Physics3d],
                  [c.physics.two, styles.two, Physics2d],
                ] as const
              ).map(([card, tone, Scene], index) => (
                <Reveal key={index} delay={index * 90}>
                  <div className={`${styles.world} ${tone}`}>
                    <Scene label={card.title} />
                    <div className={styles.worldText}>
                      <span className={styles.engineTag}>{card.engine}</span>
                      <h3>{card.title}</h3>
                      <p>{card.text}</p>
                    </div>
                  </div>
                </Reveal>
              ))}
            </div>

            <p className={styles.physicsLive}>{c.physics.live}</p>

            <ul className={styles.physicsFacts}>
              {c.physics.facts.map((fact, index) => (
                <li key={index}>
                  <Reveal delay={index * 60}>
                    <b>{fact.title}</b>
                    <p>{fact.text}</p>
                  </Reveal>
                </li>
              ))}
            </ul>
          </section>
        )}

        {c.kumi.visible && (
          <KumiTour title={c.kumi.title} text={c.kumi.text} points={c.kumi.points}>
            <KumiPreview mistake={c.kumi.mistake} />
          </KumiTour>
        )}

        {c.connections.visible && (
          <section id="connections" className={`${styles.section} ${styles.split}`}>
            <Reveal>
              <h2 className={styles.title}>{c.connections.title}</h2>
              <p className={styles.splitText}>{c.connections.text}</p>
              <h3 className={styles.sealedTitle}>{c.connections.security}</h3>
              <ul className={styles.sealed}>
                {c.connections.ciphers.map((cipher, index) => (
                  <li key={index}>{cipher}</li>
                ))}
              </ul>
            </Reveal>

            <Reveal delay={100} className={styles.splitSide}>
              <ConnectionLanes modes={c.connections.modes} labels={c.connections} />
            </Reveal>
          </section>
        )}

        {c.panel.visible && (
          <section id="panel" className={styles.section}>
            <Reveal className={styles.lead}>
              <h2 className={styles.title}>{c.panel.title}</h2>
              <p>{c.panel.text}</p>
            </Reveal>

            <Reveal delay={100}>
              <div className={styles.panel} role="img" aria-label="Preview of the panel with a list of games and a chart of players online">
                <aside className={styles.panelSide}>
                  <strong>Blackwell Forge</strong>
                  {panelGames.map((game, index) => (
                    <span key={game.name} className={index === 0 ? styles.panelActive : ""}>
                      {game.name}
                    </span>
                  ))}
                </aside>

                <div className={styles.panelMain}>
                  <div className={styles.panelHead}>
                    <div>
                      <small>{c.panel.online}</small>
                      <b>184,392</b>
                    </div>
                    <div>
                      <small>{c.panel.matches}</small>
                      <b>12,806</b>
                    </div>
                    <div>
                      <small>{c.panel.ping}</small>
                      <b>19 ms</b>
                    </div>
                  </div>

                  <div className={styles.chart}>
                    {panelChart.map((value, index) => (
                      <i key={index} style={{ height: `${value}%` }} />
                    ))}
                  </div>
                </div>
              </div>
            </Reveal>
          </section>
        )}

        {c.network.visible && (
          <section id="network" className={styles.section}>
            <Reveal className={styles.lead}>
              <h2 className={styles.title}>{c.network.title}</h2>
              <p>{c.network.text}</p>
            </Reveal>

            <Reveal delay={100}>
              <NetworkStatus labels={c.network} />
            </Reveal>
          </section>
        )}

        {c.engine.visible && (
          <section id="engine" className={styles.engine}>
            <Reveal className={styles.engineText}>
              <h2 className={styles.title}>{c.engine.title}</h2>
              <p className={styles.engineLead}>{c.engine.text}</p>
            </Reveal>

            <div className={styles.gauges}>
              {c.engine.gauges.map((gauge, index) => (
                <Gauge key={index} value={gauge.value} label={gauge.label} fill={gaugeFills[index % gaugeFills.length]} />
              ))}
            </div>

            <p className={styles.footnote}>{c.engine.footnote}</p>
          </section>
        )}

        {c.files.visible && (
          <section id="files" className={styles.store}>
            <Reveal className={styles.storeText}>
              <h2 className={styles.title}>{c.files.title}</h2>
              <p className={styles.storeLead}>{c.files.text}</p>
            </Reveal>

            <Reveal delay={120} className={styles.storeSide}>
              <SaveSlots heading={c.files.heading} files={c.files.files} saved={c.files.saved} slots={c.files.slots.map((slot, index) => ({ ...slot, scene: slotScenes[index % slotScenes.length] }))} />
            </Reveal>

            <p className={styles.storeNote}>{c.files.footnote}</p>
          </section>
        )}

        {c.testing.visible && (
          <section id="testing" className={styles.trials}>
            <Reveal className={styles.trialsText}>
              <h2 className={styles.title}>{c.testing.title}</h2>
              <p className={styles.trialsLead}>{c.testing.text}</p>
            </Reveal>

            <Reveal delay={120}>
              <dl className={styles.trialsNumbers}>
                {c.testing.numbers.map((number, index) => (
                  <div key={index}>
                    <dt>{number.value}</dt>
                    <dd>{number.label}</dd>
                  </div>
                ))}
              </dl>
            </Reveal>

            <p className={styles.trialsNote}>{c.testing.footnote}</p>
          </section>
        )}

        {c.developers.visible && (
          <section id="developers" className={`${styles.section} ${styles.split}`}>
            <Reveal>
              <h2 className={styles.title}>{c.developers.title}</h2>
              <p className={styles.splitText}>{c.developers.text}</p>

              {/* The docs of this site, only when the admin gave their address */}
              {docsUrl && (
                <a className={styles.docs} href={docsUrl}>
                  {c.developers.docs}
                  <Arrow to="right" />
                </a>
              )}
            </Reveal>

            <Reveal delay={100} className={`${styles.splitSide} ${styles.codeSide}`}>
              <CodeTabs fill />
            </Reveal>
          </section>
        )}

        {c.engines.visible && (
          <section id="engines" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.engines.title}</h2>
              <p className={styles.splitText}>{c.engines.text}</p>
            </Reveal>

            <ul className={styles.engines}>
              {c.engines.items.map((item, index) => (
                <li key={index}>
                  <Reveal delay={index * 80} className={styles.engineCell}>
                    <div className={`${styles.engineCard} ${item.status === "ready" ? styles.engineReady : item.status === "progress" ? styles.engineProgress : styles.engineSoon}`}>
                      <div className={styles.engineHead}>
                        <h3>{item.name}</h3>
                        <span className={styles.engineState}>{item.state}</span>
                      </div>
                      <p>{item.text}</p>
                      <div className={styles.engineFoot}>
                        {item.install && <code className={styles.engineInstall}>{item.install}</code>}
                        {item.href && (
                          <a className={styles.engineLink} href={item.href} target="_blank" rel="noopener noreferrer">
                            {item.link}
                            <Arrow to="right" />
                          </a>
                        )}
                      </div>
                    </div>
                  </Reveal>
                </li>
              ))}
            </ul>
          </section>
        )}

        {c.demos.visible && c.demos.items.length > 0 && (
          <section id="demos" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.demos.title}</h2>
              <p className={styles.splitText}>{c.demos.text}</p>
            </Reveal>

            {c.demos.items.map((demo, index) => (
              <Reveal key={index} delay={100}>
                <article className={styles.demo}>
                  <div className={styles.demoArt}>
                    <Image src="/landing/inkpop.svg" alt={pictureAlt[language].inkpop} width={220} height={220} className={styles.demoPop} unoptimized />
                    <span className={styles.demoLogo} aria-hidden="true">
                      {demo.name.slice(0, 3)}
                      <em>{demo.name.slice(3)}</em>
                    </span>
                  </div>

                  <div className={styles.demoText}>
                    <span className={styles.demoTags}>{demo.tags}</span>
                    <h3>{demo.name}</h3>
                    <p>{demo.text}</p>
                    {demo.uses && <p className={styles.demoUses}>{demo.uses}</p>}
                    <div className={styles.demoActions}>
                      {demo.href && (
                        <a className={styles.docs} href={demo.href} download>
                          {demo.download}
                          <Arrow to="right" />
                        </a>
                      )}
                      {demo.store && <span className={styles.demoStore}>{demo.store}</span>}
                    </div>
                  </div>
                </article>
              </Reveal>
            ))}
          </section>
        )}

        {c.stories.visible && stories.length > 0 && (
          <section id="stories" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.stories.title}</h2>
            </Reveal>

            <Reveal delay={100}>
              <Stories items={stories} />
            </Reveal>
          </section>
        )}

        {pricing && (
          <section id="pricing" className={styles.section}>
            <Reveal>
              <h2 className={styles.title}>{c.pricing.title}</h2>
            </Reveal>

            <PricingPlans
              words={c.pricing}
              cards={cards}
              offers={offers?.enabled ? offers.offers : null}
              intervals={offers?.enabled ? offers.intervals : null}
            />
          </section>
        )}

        {c.faq.visible && (
          <section id="faq" className={`${styles.section} ${styles.split}`}>
            <Reveal>
              <h2 className={styles.title}>{c.faq.title}</h2>
            </Reveal>

            <Reveal delay={100} className={styles.splitSide}>
              <Faq items={c.faq.items} />
            </Reveal>
          </section>
        )}

        {c.closing.visible && (
          <section className={styles.closing}>
            <h2>{c.closing.title}</h2>
            <StartLink label={c.closing.button} open={c.nav.open} />
          </section>
        )}
      </main>

      {c.footer.visible && (
        <PageLinks language={language} docs={docsUrl} pricing={pricing}>
          {c.footer.note && <p>{c.footer.note}</p>}
          <p>{c.footer.credit}</p>
        </PageLinks>
      )}
    </>
  );
}

// The dials and the pictures of the slots belong to the design, they stay the same whatever the words say
const gaugeFills = [0.72, 0.9, 0.56];
const slotScenes = ["meadow", "peaks", "lake"] as const;

// The card a link to this site opens into on Discord, X or a search result, from the words of the admin
export async function generateMetadata(): Promise<Metadata> {
  const site = await getSite();
  const origin = await siteOrigin();
  const { seo } = landingContent(site.language, site.content);
  const image = { url: `${origin}/share-image`, width: 1200, height: 630, alt: seo.title, type: "image/png" };

  return {
    metadataBase: new URL(origin),
    title: { absolute: seo.title },
    description: seo.description,
    alternates: { canonical: "/" },
    robots: site.public && seo.visible ? { index: true, follow: true } : { index: false, follow: false },
    openGraph: { type: "website", url: "/", siteName: "Ansekai", title: seo.title, description: seo.description, locale: site.language === "tr" ? "tr_TR" : "en_US", images: [image] },
    twitter: { card: "summary_large_image", title: seo.title, description: seo.description, images: [image] },
  };
}

// What a search engine reads as facts about the site, the less it guesses the better it shows it
// The plans with their prices, and the questions of the landing, a search result can show them as they are
async function StructuredData({ content, cards, offers, docsUrl }: { content: LandingContent; cards: PlanCard[]; offers: PublicOffers | null; docsUrl: string }) {
  const origin = await siteOrigin();
  const data = {
    "@context": "https://schema.org",
    "@graph": [
      { "@type": "WebSite", "@id": `${origin}/#website`, name: "Ansekai", url: `${origin}/`, description: content.seo.description, publisher: { "@id": `${origin}/#organization` } },
      {
        "@type": "Organization",
        "@id": `${origin}/#organization`,
        name: "Ansekai",
        url: `${origin}/`,
        logo: `${origin}/icon.svg`,
        ...(docsUrl ? { sameAs: [docsUrl] } : {}),
      },
      {
        "@type": "SoftwareApplication",
        name: "Ansekai",
        url: `${origin}/`,
        description: content.seo.description,
        applicationCategory: "DeveloperApplication",
        operatingSystem: "Linux",
        image: `${origin}/share-image`,
        publisher: { "@id": `${origin}/#organization` },
        ...(docsUrl ? { softwareHelp: { "@type": "CreativeWork", url: docsUrl } } : {}),
        ...(cards.length > 0
          ? {
              offers: cards.map((card) => {
                const price = monthlyPrice(card, offers);

                return {
                  "@type": "Offer",
                  name: card.name,
                  price: price.amount.toFixed(2),
                  priceCurrency: price.currency,
                  url: `${origin}/#pricing`,
                  category: card.id === freePlan ? "free" : "subscription",
                };
              }),
            }
          : {}),
      },
      ...(content.faq.visible && content.faq.items.length > 0
        ? [
            {
              "@type": "FAQPage",
              mainEntity: content.faq.items.map((item) => ({ "@type": "Question", name: item.question, acceptedAnswer: { "@type": "Answer", text: item.answer } })),
            },
          ]
        : []),
    ],
  };

  // A < in a word of the admin must not close the script
  return <script type="application/ld+json" dangerouslySetInnerHTML={{ __html: JSON.stringify(data).replace(/</g, "\\u003c") }} />;
}

async function SiteLanding() {
  const client = (await headers()).get("x-ansekai-client");
  const [site, offers, jams] = await Promise.all([getSite(), publicOffers(client), fetchShownJams(client)]);
  const content = landingContent(site.language, site.content);
  const cards = cardsOf(content.pricing, plansOnShow(site, offers), site.language);

  return (
    <>
      {listed(site) && <StructuredData content={content} cards={cards} offers={offers} docsUrl={site.docsUrl ?? ""} />}
      <Landing content={content} docsUrl={site.docsUrl ?? ""} language={site.language} cards={cards} offers={offers} hero={site.hero} jams={jams} />
    </>
  );
}

export default function LandingPage() {
  return (
    <Suspense fallback={null}>
      <SiteLanding />
    </Suspense>
  );
}
