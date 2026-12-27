import type { Metadata } from "next";
import { Fragment, type CSSProperties } from "react";
import Image from "next/image";
import Link from "next/link";
import { notFound } from "next/navigation";

import { Logo } from "@/components/logo";
import { Arrow } from "@/components/ui/arrow";
import { renderInline } from "@/lib/markdown";
import { docsAddress, pages, siteAddress, type PageGroup, type PageInfo } from "@/lib/pages";
import { pageContent } from "@/lib/pages/content";
import { worldOf, type View, type World } from "@/lib/pages/worlds";
import type { Block, PageContent } from "@/lib/pages/types";

import styles from "./article.module.css";
import { Fold } from "./fold";
import { PageLinks } from "./page-links";
import { Slider } from "./slider";

// The template of every page of lib/pages. It is built once into plain HTML, so nothing here asks for a header, a cookie or the settings of
// the site: the proxy decides who sees it, and the whole text is there without scripts

function pageOf(group: PageGroup, slug: string): PageInfo {
  return pages.find((page) => page.path === `/${group}/${slug}`) ?? notFound();
}

export function articleSlugs(group: PageGroup) {
  return pages.filter((page) => page.group === group).map((page) => ({ slug: page.path.split("/")[2] }));
}

// The address is always the one of ansekai.dev, a copy on another server tells search engines where the original is
export function articleMetadata(group: PageGroup, slug: string): Metadata {
  const page = pageOf(group, slug);
  const image = { url: "/share-image", width: 1200, height: 630, alt: "Ansekai, an open source backend for multiplayer games", type: "image/png" };

  return {
    metadataBase: new URL(siteAddress),
    title: { absolute: page.title },
    description: page.description,
    alternates: { canonical: page.path },
    openGraph: { type: "article", url: page.path, siteName: "Ansekai", title: page.heading, description: page.description, locale: "en_US", modifiedTime: page.updated, images: [image] },
    twitter: { card: "summary_large_image", title: page.heading, description: page.description, images: [image] },
  };
}

function dayText(day: string) {
  return new Date(`${day}T00:00:00Z`).toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric", timeZone: "UTC" });
}

// The texts are constants of this repository, renderInline still shows raw HTML as text and drops a link that leads somewhere unsafe
function inline(text: string) {
  return { dangerouslySetInnerHTML: { __html: renderInline(text) } };
}

function plain(text: string) {
  return text.replace(/\[([^\]]*)\]\([^)]*\)/g, "$1").replace(/`/g, "");
}

function anchor(heading: string) {
  return heading.toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "");
}

// Every row is a card of its own. On a phone the cells of a wide one stand below each other, the roles keep it a table for a screen reader then
function Table({ head, rows, label }: { head: string[]; rows: string[][]; label: string }) {
  return (
    <table className={head.length > 2 ? `${styles.table} ${styles.wide}` : `${styles.table} ${styles.small}`} role="table" aria-label={label}>
      <thead role="rowgroup">
        <tr role="row">
          {head.map((cell, index) =>
            cell ? (
              <th key={index} scope="col" role="columnheader">
                {cell}
              </th>
            ) : (
              <td key={index} role="cell" />
            ),
          )}
        </tr>
      </thead>
      <tbody role="rowgroup">
        {rows.map((row, index) => (
          <tr key={index} role="row">
            <th scope="row" role="rowheader" {...inline(row[0])} />
            {row.slice(1).map((cell, column) => (
              <td key={column} role="cell" data-head={head[column + 1]}>
                <span {...inline(cell)} />
              </td>
            ))}
          </tr>
        ))}
      </tbody>
    </table>
  );
}

function Piece({ block, heading }: { block: Block; heading: string }) {
  if ("text" in block) {
    return <p {...inline(block.text)} />;
  }

  if ("list" in block) {
    return (
      <ul className={styles.list}>
        {block.list.map((item) => (
          <li key={item} {...inline(item)} />
        ))}
      </ul>
    );
  }

  if ("steps" in block) {
    return (
      <ol className={styles.steps}>
        {block.steps.map((step) => (
          <li key={step}>
            <span {...inline(step)} />
          </li>
        ))}
      </ol>
    );
  }

  if ("table" in block) {
    return <Table {...block.table} label={heading} />;
  }

  // The box scrolls sideways, the tab index lets the keyboard scroll it too
  return (
    <figure className={styles.code}>
      <figcaption>{block.label}</figcaption>
      <pre tabIndex={0} aria-label={`${block.label}, ${heading}`}>
        <code>{block.code}</code>
      </pre>
    </figure>
  );
}

type Section = PageContent["sections"][number];

const isChoice = (section: Section) => /^Choose .+ when$/.test(section.heading);

// One of the closer pictures. It is big from the start, so it comes in the size of the screen
function Picture({ view, sizes, className }: { view: View; sizes: string; className?: string }) {
  return <Image className={className} src={`/worlds/${view.file}.webp`} width={1600} height={898} sizes={sizes} alt={view.alt} />;
}

// When to take the one and when the other: one frame with the places of all sides, and what speaks for each on a sheet in front of its own
function Choices({ sections, sides }: { sections: Section[]; sides: NonNullable<World["choices"]> }) {
  const isOurs = (section: Section) => section.heading.includes("Ansekai");
  const ordered = [...sections.filter(isOurs), ...sections.filter((section) => !isOurs(section))];
  const looks = [sides.ours, ...sides.theirs];
  const names = ordered.map((section) => section.heading.replace(/^Choose (.+) when$/, "$1"));

  return (
    <div className={styles.choices}>
      <Slider label={names.join(", ")} sides={names.map((name, index) => ({ name, picture: <Picture view={looks[index]} sizes="(max-width: 80rem) 100vw, 76rem" /> }))} />

      <div className={ordered.length > 2 ? `${styles.sheets} ${styles.three}` : styles.sheets}>
        {ordered.map((section) => (
          <section key={section.heading} id={anchor(section.heading)}>
            <h2>{section.heading}</h2>
            {section.blocks.map((block, place) => (
              <Piece key={place} block={block} heading={section.heading} />
            ))}
          </section>
        ))}
      </div>
    </div>
  );
}

// A heading beside its texts. What needs room, a table or code, goes over the whole width under them
function Part({ section }: { section: Section }) {
  const isWide = (block: Block) => "table" in block || "code" in block;
  const first = section.blocks.findIndex(isWide);
  const beside = first === -1 ? section.blocks : section.blocks.slice(0, first);
  const rest = first === -1 ? [] : section.blocks.slice(first);
  const codeBeside = rest.length > 0 && "code" in rest[0] && beside.length > 0;

  return (
    <section id={anchor(section.heading)} className={codeBeside ? `${styles.part} ${styles.withCode}` : styles.part}>
      <div className={styles.lead}>
        <h2>{section.heading}</h2>
        {codeBeside && beside.map((block, index) => <Piece key={index} block={block} heading={section.heading} />)}
      </div>

      <div className={styles.side}>
        {(codeBeside ? rest.slice(0, 1) : beside).map((block, index) => (
          <Piece key={index} block={block} heading={section.heading} />
        ))}
      </div>

      {rest.length > (codeBeside ? 1 : 0) && (
        <div className={styles.wideSide}>
          {(codeBeside ? rest.slice(1) : rest).map((block, index) => (
            <Piece key={index} block={block} heading={section.heading} />
          ))}
        </div>
      )}
    </section>
  );
}

// Facts a search engine reads: the article, the questions exactly as the page shows them, and the way here from the landing
function StructuredData({ page, content }: { page: PageInfo; content: PageContent }) {
  const address = `${siteAddress}${page.path}`;
  const organization = { "@type": "Organization", "@id": `${siteAddress}/#organization`, name: "Ansekai", url: `${siteAddress}/`, logo: `${siteAddress}/icon.svg` };
  const data = {
    "@context": "https://schema.org",
    "@graph": [
      {
        "@type": page.group === "compare" ? "Article" : "TechArticle",
        "@id": `${address}#article`,
        headline: page.heading,
        description: page.description,
        dateModified: page.updated,
        inLanguage: "en",
        mainEntityOfPage: address,
        image: [`${siteAddress}/worlds/${worldOf(page.path).scene}.webp`, `${siteAddress}/share-image`],
        author: organization,
        publisher: { "@id": organization["@id"] },
        about: { "@type": "SoftwareApplication", name: "Ansekai", url: `${siteAddress}/`, applicationCategory: "DeveloperApplication", operatingSystem: "Linux" },
      },
      {
        "@type": "FAQPage",
        "@id": `${address}#questions`,
        mainEntity: content.questions.map((item) => ({ "@type": "Question", name: item.question, acceptedAnswer: { "@type": "Answer", text: plain(item.answer) } })),
      },
      {
        "@type": "BreadcrumbList",
        itemListElement: [
          { "@type": "ListItem", position: 1, name: "Ansekai", item: `${siteAddress}/` },
          { "@type": "ListItem", position: 2, name: page.label, item: address },
        ],
      },
    ],
  };

  return <script type="application/ld+json" dangerouslySetInnerHTML={{ __html: JSON.stringify(data).replace(/</g, "\\u003c") }} />;
}

export function Article({ group, slug }: { group: PageGroup; slug: string }) {
  const page = pageOf(group, slug);
  const content = pageContent[page.path];
  const related = content.related.map((path) => pages.find((other) => other.path === path)).filter((other) => other !== undefined);
  const world = worldOf(page.path);
  const choices = content.sections.filter(isChoice);
  const others = content.sections.filter((section) => !isChoice(section));
  const colors = {
    "--words": world.words,
    "--accent": world.accent,
    "--accent-soft": world.soft,
    "--behind": world.words === "#ffffff" ? world.accent : world.soft, // The headline is read before its picture is there
  } as CSSProperties;

  return (
    <div className={styles.page} style={colors}>
      <StructuredData page={page} content={content} />

      <header className={styles.header}>
        <Logo href="/" />
        <nav className={styles.links} aria-label="Site">
          <a href={docsAddress}>Docs</a>
          <Link href="/#pricing">Pricing</Link>
          <Link className="button" href="/login">
            Get started
          </Link>
        </nav>
      </header>

      <main>
        <div className={group === "compare" ? `${styles.hero} ${styles.versus}` : styles.hero}>
          <picture>
            <source media="(max-aspect-ratio: 1/1)" srcSet={`/worlds/${world.scene}-phone.webp`} width={900} height={1500} />
            {/* The first thing of the page and already in its sizes, the optimizer would only add a step */}
            <img
              src={`/worlds/${world.scene}.webp`}
              srcSet={`/worlds/${world.scene}-small.webp 1280w, /worlds/${world.scene}.webp 2400w`}
              sizes="100vw"
              width={2400}
              height={1347}
              alt={world.alt}
              fetchPriority="high"
              decoding="async"
            />
          </picture>
          <div className={styles.words}>
            <h1>{page.heading}</h1>
          </div>
          {world.flags && (
            <div className={styles.flags} aria-hidden="true">
              <span>Ansekai</span>
              <span>{page.label}</span>
            </div>
          )}
        </div>

        <article className={styles.body}>
          <p className={styles.answer} {...inline(content.answer)} />
          <p className={styles.checked}>
            Updated <time dateTime={page.updated}>{dayText(page.updated)}</time>
            {content.checked && <>. Facts and prices of others read on {dayText(content.checked)}</>}
          </p>

          {world.choices && choices.length > 0 && <Choices sections={choices} sides={world.choices} />}

          {others.map((section) => (
            <Fragment key={section.heading}>
              {world.view?.before === section.heading && <Picture className={styles.view} view={world.view} sizes="(max-width: 80rem) 100vw, 76rem" />}
              <Part section={section} />
            </Fragment>
          ))}

          <section className={styles.asked} id="questions">
            <h2>Questions</h2>
            <div>
              {content.questions.map((item) => (
                <div key={item.question}>
                  <h3>{item.question}</h3>
                  <p {...inline(item.answer)} />
                </div>
              ))}
            </div>
          </section>

          <nav className={styles.related} aria-label="Read on">
            {related.slice(0, related.length < 6 ? 3 : 6).map((other) => {
              const place = worldOf(other.path);

              return (
                <Link key={other.path} href={other.path} style={{ color: place.words, background: place.words === "#ffffff" ? place.accent : place.soft }}>
                  <Image src={`/worlds/${place.scene}-small.webp`} width={1280} height={719} sizes="(max-width: 40rem) 100vw, 25rem" alt="" />
                  <b>{other.heading}</b>
                  <Arrow to="right" />
                </Link>
              );
            })}
          </nav>

          <div className={styles.sources}>
            <Fold
              id="sources"
              head={
                <>
                  <h2>Sources</h2>
                  <span>{content.sources.length} pages</span>
                </>
              }
            >
              <ul>
                {content.sources.map((source) => (
                  <li key={source.url}>
                    <a href={source.url}>{source.name}</a>
                  </li>
                ))}
              </ul>
            </Fold>
          </div>
        </article>
      </main>

      <PageLinks current={page.path} docs={docsAddress} legalLanguage="en" />
    </div>
  );
}
