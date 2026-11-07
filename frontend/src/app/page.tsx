import Image from "next/image";
import Link from "next/link";

import { Logo } from "@/components/logo";
import { Reveal } from "@/components/motion/reveal";
import { TiltCard } from "@/components/motion/tilt-card";
import { CodeTabs } from "@/components/site/code-tabs";
import { Faq } from "@/components/site/faq";
import { GameMarquee } from "@/components/site/game-marquee";
import { Gauge } from "@/components/site/gauge";
import { GenreGrid } from "@/components/site/genre-grid";
import { LaunchChart } from "@/components/site/launch-chart";
import { LiveBoard } from "@/components/site/live-board";
import { NetworkStatus } from "@/components/site/network-status";
import { PlanCompare } from "@/components/site/plan-compare";
import { StartLink } from "@/components/site/start-link";
import { StatStrip } from "@/components/site/stat-strip";
import { Stories } from "@/components/site/stories";
import { ModelStage } from "@/components/world/model-stage";
import { ScrollWorld } from "@/components/world/scroll-world";
import { crew, panelChart, panelGames, plans, regions, seasonTiers } from "@/lib/site-data";

import styles from "./page.module.css";

export default function LandingPage() {
  return (
    <>
      <header className={styles.nav}>
        <Logo href="/" />
        <nav className={styles.links} aria-label="Sections">
          <a href="#games">Games</a>
          <a href="#features">Features</a>
          <a href="#panel">Panel</a>
          <a href="#engine">Engine</a>
          <a href="#developers">Developers</a>
          <a href="#pricing">Pricing</a>
          <a href="#faq">FAQ</a>
        </nav>
        <StartLink label="Get started" />
      </header>

      <main className={styles.main}>
        <section className={styles.hero}>
          <Reveal>
            <h1 className={styles.headline}>One backend for every kind of world</h1>
          </Reveal>

          <Reveal delay={100} className={styles.heroSide}>
            <p>Servers, matchmaking, player data and a panel to run them, whatever you&apos;re building.</p>
            <StartLink label="Start building" />
          </Reveal>

          <Reveal delay={180} className={styles.heroStage}>
            <ModelStage model="world" />
          </Reveal>
        </section>

        <StatStrip />
        <GameMarquee />

        <ScrollWorld />

        <section id="games" className={styles.section}>
          <Reveal>
            <h2 className={styles.title}>Built for the game you&apos;re making</h2>
          </Reveal>

          <ul className={styles.crew}>
            {crew.map((member, index) => (
              <li key={member.title}>
                <Reveal delay={index * 90}>
                  <TiltCard className={styles.member}>
                    <div className={styles.portrait} style={{ background: member.tone }}>
                      <Image className={styles.character} src={member.image} width={member.width} height={member.height} alt="" />
                    </div>
                    <h3>{member.title}</h3>
                    <p>{member.text}</p>
                  </TiltCard>
                </Reveal>
              </li>
            ))}
          </ul>

          <Reveal>
            <GenreGrid />
          </Reveal>
        </section>

        <section id="features" className={styles.section}>
          <Reveal>
            <h2 className={styles.title}>Everything players expect, ready on day one</h2>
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
                <h3>Matchmaking</h3>
                <p>Fair fights by skill, ping and party size.</p>
              </div>
            </Reveal>

            <Reveal delay={80} className={styles.radarCell}>
              <div className={styles.radar}>
                <div className={styles.minimap} aria-hidden="true">
                  <span className={styles.zone} />
                  <span className={styles.sweep} />
                  {regions.map((region) => (
                    <i key={region.name} style={{ left: `${region.x}%`, top: `${region.y}%` }} />
                  ))}
                </div>
                <h3>Global regions</h3>
                <p>Players land on the closest server.</p>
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
                <h3>Cloud saves</h3>
                <p>Progress follows players across devices.</p>
              </div>
            </Reveal>

            <Reveal delay={160} className={styles.seasonCell}>
              <div className={styles.season}>
                <h3>Live ops</h3>
                <p>Run a season from the browser, without shipping a patch.</p>
                <ol className={styles.track}>
                  {seasonTiers.map((tier, index) => (
                    <li key={tier} className={index < 2 ? styles.tierDone : ""}>
                      <span>{index + 1}</span>
                      {tier}
                    </li>
                  ))}
                </ol>
              </div>
            </Reveal>

            <Reveal delay={200} className={styles.lootCell}>
              <TiltCard className={styles.loot}>
                <h3>Economy</h3>
                <p>Stores, currencies and a ledger for every item.</p>
                <div className={styles.cards} aria-hidden="true">
                  <span />
                  <span />
                  <span />
                </div>
              </TiltCard>
            </Reveal>
          </div>
        </section>

        <section id="live" className={styles.section}>
          <Reveal className={styles.lead}>
            <h2 className={styles.title}>Something is always happening</h2>
            <p>Every win, record and wipe across your games lands in one feed, next to a ladder that spans all of them.</p>
          </Reveal>

          <Reveal delay={100}>
            <LiveBoard />
          </Reveal>
        </section>

        <section id="panel" className={styles.section}>
          <Reveal className={styles.lead}>
            <h2 className={styles.title}>All your games, on one screen</h2>
            <p>One account for the whole studio. See who is online and step in when something breaks.</p>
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
                    <small>Players online</small>
                    <b>184,392</b>
                  </div>
                  <div>
                    <small>Matches running</small>
                    <b>12,806</b>
                  </div>
                  <div>
                    <small>Median ping</small>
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

        <section id="network" className={styles.section}>
          <Reveal className={styles.lead}>
            <h2 className={styles.title}>Launch night is the easy part</h2>
            <p>Rooms open as players arrive and close when they leave, so a quiet Tuesday costs less than a launch.</p>
          </Reveal>

          <Reveal delay={100}>
            <LaunchChart />
          </Reveal>

          <Reveal delay={100}>
            <NetworkStatus />
          </Reveal>
        </section>

        <section id="engine" className={styles.engine}>
          <Reveal className={styles.engineText}>
            <h2 className={styles.title}>Under the hood, an engine we wrote ourselves</h2>
            <p className={styles.engineLead}>Kagune is our C++ network engine on Linux io_uring.</p>
          </Reveal>

          <div className={styles.gauges}>
            <Gauge value="1.84M" label="HTTP requests a second" fill={0.72} />
            <Gauge value="4M" label="UDP packets received a second" fill={0.9} />
            <Gauge value="4.6 µs" label="Average UDP latency" fill={0.56} />
          </div>

          <p className={styles.footnote}>Measured on one 16 core machine over loopback. Real networks add their own latency.</p>
        </section>

        <section id="developers" className={`${styles.section} ${styles.split}`}>
          <Reveal>
            <h2 className={styles.title}>A few lines from queue to match</h2>
            <p className={styles.splitText}>Join a queue, wait for a room and connect. Everything between those steps runs on our side.</p>
          </Reveal>

          <Reveal delay={100} className={styles.splitSide}>
            <CodeTabs />
          </Reveal>
        </section>

        <section id="stories" className={styles.section}>
          <Reveal>
            <h2 className={styles.title}>Studios that stopped babysitting servers</h2>
          </Reveal>

          <Reveal delay={100}>
            <Stories />
          </Reveal>
        </section>

        <section id="pricing" className={styles.section}>
          <Reveal>
            <h2 className={styles.title}>Start small, level up with your players</h2>
          </Reveal>

          <ul className={styles.plans}>
            {plans.map((plan, index) => (
              <li key={plan.name}>
                <Reveal delay={index * 90} className={styles.planWrap}>
                  <div className={`${styles.plan} ${plan.featured ? styles.featured : ""}`}>
                    <h3>
                      {plan.name}
                      {plan.featured && <span className={styles.popular}>Most popular</span>}
                    </h3>
                    <p className={styles.price}>{plan.price}</p>
                    <p className={styles.note}>{plan.note}</p>
                    <ul>
                      {plan.perks.map((perk) => (
                        <li key={perk}>{perk}</li>
                      ))}
                    </ul>
                    <Link className={styles.choose} href="/login">
                      {plan.action}
                      <span aria-hidden="true">→</span>
                    </Link>
                  </div>
                </Reveal>
              </li>
            ))}
          </ul>

          <Reveal>
            <PlanCompare />
          </Reveal>
        </section>

        <section id="faq" className={`${styles.section} ${styles.split}`}>
          <Reveal>
            <h2 className={styles.title}>Questions before you start</h2>
          </Reveal>

          <Reveal delay={100} className={styles.splitSide}>
            <Faq />
          </Reveal>
        </section>

        <section className={styles.closing}>
          <h2>Your players will never see any of this</h2>
          <StartLink label="Start building" />
        </section>
      </main>

      <footer className={styles.footer}>
        <span>Anteiku</span>
        <span>Games, studios, people, code and figures here are samples, except the engine numbers.</span>
        <span>
          Art: Medieval Hexagon and Adventurers packs by Kay Lousberg (CC0), RobotExpressive by Tomás Laulhé (CC0).
        </span>
      </footer>
    </>
  );
}
